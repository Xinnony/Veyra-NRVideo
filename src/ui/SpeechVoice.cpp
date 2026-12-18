// SPDX-License-Identifier: GPL-3.0-only
#include "SpeechVoice.h"

#include "veyra/Log.h"

#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.SpeechSynthesis.h>
#include <winrt/Windows.Storage.Streams.h>

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cwchar>
#include <cstring>
#include <cwctype>
#include <deque>
#include <format>
#include <map>
#include <mutex>
#include <thread>

namespace veyra::ui {
namespace {
using namespace winrt::Windows::Media::SpeechSynthesis;
using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;

// A line older than this when its turn comes is skipped: hearing it after the
// scene has moved on is worse than not hearing it.
constexpr auto kMaxLineAge = std::chrono::seconds(6);
// With newer lines waiting, a line this late is skipped too (the voice catches up).
constexpr auto kLateBehind = std::chrono::milliseconds(3000);
constexpr size_t kMaxWaiting = 2;
// Characters heard at the same time, at most.
constexpr size_t kMaxLanes = 3;
constexpr size_t kMaxTextChars = 400;

std::wstring lower(std::wstring s) {
    std::ranges::transform(s, s.begin(), [](wchar_t c) { return wchar_t(std::towlower(c)); });
    return s;
}
std::wstring primary(const std::wstring& tag) { return tag.substr(0, tag.find(L'-')); }

// Exact tag first (fr-FR), then the same primary language (fr -> fr-FR, fr-CA).
std::optional<VoiceInformation> findVoice(const std::wstring& language) {
    if (language.empty()) return std::nullopt;
    const auto wanted = lower(language);
    std::optional<VoiceInformation> sameLanguage;
    for (const auto& voice : SpeechSynthesizer::AllVoices()) {
        const auto tag = lower(std::wstring(voice.Language()));
        if (tag == wanted) return voice;
        if (!sameLanguage && primary(tag) == primary(wanted)) sameLanguage = voice;
    }
    return sameLanguage;
}

// 16 = 16-bit PCM, 32 = 32-bit float (plain or extensible), 0 = anything else.
int sampleKind(const std::vector<uint8_t>& format) {
    if (format.size() < sizeof(WAVEFORMATEX)) return 0;
    const auto* f = reinterpret_cast<const WAVEFORMATEX*>(format.data());
    WORD tag = f->wFormatTag;
    if (tag == WAVE_FORMAT_EXTENSIBLE && format.size() >= sizeof(WAVEFORMATEXTENSIBLE)) {
        // The subformat GUIDs carry the plain format tag in Data1.
        const auto data1 = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(format.data())->SubFormat.Data1;
        tag = data1 == WAVE_FORMAT_IEEE_FLOAT || data1 == WAVE_FORMAT_PCM ? WORD(data1) : WORD(0);
    }
    if (tag == WAVE_FORMAT_PCM && f->wBitsPerSample == 16) return 16;
    if (tag == WAVE_FORMAT_IEEE_FLOAT && f->wBitsPerSample == 32) return 32;
    return 0;
}

// SynthesizeTextToStreamAsync returns a RIFF/WAVE file; keep fmt and data.
std::optional<SpeechAudio> parseWav(const std::vector<uint8_t>& file) {
    if (file.size() < 12 || std::memcmp(file.data(), "RIFF", 4) || std::memcmp(file.data() + 8, "WAVE", 4))
        return std::nullopt;
    SpeechAudio wav;
    for (size_t at = 12; at + 8 <= file.size();) {
        uint32_t size = 0;
        std::memcpy(&size, file.data() + at + 4, 4);
        const size_t body = at + 8;
        const size_t available = std::min<size_t>(size, file.size() - body);
        if (!std::memcmp(file.data() + at, "fmt ", 4)) wav.format.assign(file.begin() + body, file.begin() + body + available);
        else if (!std::memcmp(file.data() + at, "data", 4)) wav.pcm.assign(file.begin() + body, file.begin() + body + available);
        at = body + size + (size & 1);
    }
    if (wav.format.size() < sizeof(PCMWAVEFORMAT) || wav.pcm.empty()) return std::nullopt;
    if (wav.format.size() < sizeof(WAVEFORMATEX)) wav.format.resize(sizeof(WAVEFORMATEX), 0);
    return wav;
}

class WindowsSynth final : public SpeechSynth {
public:
    bool setLanguage(const std::wstring& language) override {
        language_ = language;
        const auto voice = findVoice(language);
        if (!voice) return false;
        synth_.Voice(*voice);
        log::info("live-voice", std::format("windows voice={} language={}", winrt::to_string(voice->DisplayName()),
            winrt::to_string(voice->Language())));
        return true;
    }
    bool setVoice(const std::wstring& key) override {
        const auto id = parseVoiceKey(key, tune_);
        try { synth_.Options().AudioPitch(tune_.pitch); } catch (...) {}
        if (!id.empty()) {
            for (const auto& voice : SpeechSynthesizer::AllVoices()) {
                if (std::wstring(voice.Id()) != id) continue;
                synth_.Voice(voice);
                return true;
            }
        }
        if (const auto voice = findVoice(language_)) synth_.Voice(*voice);
        return id.empty();
    }
    std::optional<SpeechAudio> synthesize(const std::wstring& text, double rate) override {
        synth_.Options().SpeakingRate(std::clamp(rate * tune_.rate, 0.5, 3.0));
        const auto stream = synth_.SynthesizeTextToStreamAsync(winrt::hstring(text)).get();
        const auto size = uint32_t(stream.Size());
        winrt::Windows::Storage::Streams::DataReader reader(stream.GetInputStreamAt(0));
        reader.LoadAsync(size).get();
        std::vector<uint8_t> file(size);
        reader.ReadBytes(file);
        return parseWav(file);
    }
private:
    SpeechSynthesizer synth_;
    std::wstring language_;
    VoiceTune tune_;
};
} // namespace

std::unique_ptr<SpeechSynth> makeWindowsSynth() { return std::make_unique<WindowsSynth>(); }

// One playback lane: its own queue, synth and output stream. Lines of one
// lane are said one after the other; SpeechVoice runs a few lanes so that
// characters who speak at the same time are heard at the same time.
struct SpeechLane {
    struct Line {
        std::wstring text;
        Clock::time_point queuedAt;
        std::wstring voice;
    };

    // A line's samples, growing while a streaming engine still delivers them.
    struct LineAudio {
        std::mutex mutex;
        std::condition_variable more;
        std::vector<uint8_t> format; // set before the line goes to the player
        std::vector<uint8_t> pcm;
        bool done = false;
    };
    // A synthesized line waiting for the player.
    struct Ready {
        std::shared_ptr<LineAudio> audio;
        uint64_t generation = 0;
    };

    SpeechVoice::SynthFactory factory;
    SpeechVoice::SpeakingChanged onSpeaking;
    std::mutex mutex;
    std::condition_variable wake, playWake;
    std::deque<Line> waiting;
    std::deque<Ready> ready; // at most one: the next line is made while this one plays
    std::wstring language;
    std::atomic<float> volume{1.0f};
    std::atomic<bool> normalize{false};
    // Voice thread only: each voice's recent loudness (dBFS), so a streamed
    // line can be levelled before all of it has arrived.
    std::map<std::wstring, double> voiceLevels;
    std::atomic<uint64_t> generation{0};
    bool stop = false, speaking = false, playing = false;
    bool making = false;  // the worker is synthesizing a line taken from waiting
    std::wstring channel; // the character of the latest line (empty: unnamed)
    std::thread worker, player;

    ~SpeechLane() {
        {
            std::lock_guard lock(mutex);
            stop = true;
            waiting.clear();
            ready.clear();
            ++generation;
        }
        wake.notify_all();
        playWake.notify_all();
        if (worker.joinable()) worker.join();
        // The worker starts the player under the lock; it has stopped by now.
        if (player.joinable()) player.join();
    }
    // Under the lock: something is waiting, being made or playing.
    bool busy() const { return playing || making || !waiting.empty() || !ready.empty(); }
    size_t load() const { return waiting.size() + ready.size() + (playing ? 1 : 0) + (making ? 1 : 0); }
    // Under the lock: drops what waits and stops the line being made or played.
    void cut() {
        waiting.clear();
        ready.clear();
        ++generation;
    }
    // Under the lock.
    void push(Line line) {
        while (waiting.size() >= kMaxWaiting) waiting.pop_front();
        waiting.push_back(std::move(line));
        if (!worker.joinable()) worker = std::thread([this] { run(); });
    }

    void setSpeaking(bool value) {
        if (speaking == value) return;
        speaking = value;
        if (onSpeaking) onSpeaking(value);
    }
    // Under the lock: nothing left to say.
    void settle() {
        if (waiting.empty() && ready.empty() && !playing) setSpeaking(false);
    }

    // Plays the synthesized lines one after the other, on its own thread so the
    // next line is synthesized meanwhile (ElevenLabs takes a network round trip).
    void playLoop() {
        try { winrt::init_apartment(winrt::apartment_type::multi_threaded); } catch (...) {}
        for (;;) {
            Ready next;
            {
                std::unique_lock lock(mutex);
                playWake.wait(lock, [this] { return stop || !ready.empty(); });
                if (stop) break;
                next = std::move(ready.front());
                ready.pop_front();
                playing = true;
                setSpeaking(true);
            }
            wake.notify_one(); // room for the next line
            if (next.generation == generation.load()) play(next.audio, next.generation);
            std::lock_guard lock(mutex);
            playing = false;
            settle();
        }
    }

    void run() {
        try { winrt::init_apartment(winrt::apartment_type::multi_threaded); } catch (...) {}
        std::unique_ptr<SpeechSynth> synth;
        try { synth = factory(); } catch (...) {}
        if (!synth) log::warn("live-voice", "speech engine unavailable");
        std::wstring voiceLanguage, lineVoice;
        bool haveVoice = false, languageSet = false;
        for (;;) {
            Line line;
            std::wstring wantedLanguage;
            uint64_t lineGeneration = 0;
            size_t stillWaiting = 0;
            bool busy = false;
            {
                std::unique_lock lock(mutex);
                making = false;
                settle();
                // One line ahead of the player at most.
                wake.wait(lock, [this] { return stop || (!waiting.empty() && ready.empty()); });
                if (stop) break;
                line = std::move(waiting.front());
                waiting.pop_front();
                making = true;
                stillWaiting = waiting.size();
                busy = playing;
                wantedLanguage = language;
                lineGeneration = generation.load();
            }
            const auto age = Clock::now() - line.queuedAt;
            if (!synth || age > kMaxLineAge || (stillWaiting && age > kLateBehind)) {
                if (synth) log::info("live-voice", std::format("line skipped ageMs={} waiting={}",
                    std::chrono::duration_cast<std::chrono::milliseconds>(age).count(), stillWaiting));
                continue;
            }
            try {
                if (!languageSet || wantedLanguage != voiceLanguage) {
                    voiceLanguage = wantedLanguage;
                    languageSet = true;
                    haveVoice = synth->setLanguage(voiceLanguage);
                    lineVoice.clear();
                    if (!haveVoice) log::warn("live-voice", std::format("no voice for {}", winrt::to_string(voiceLanguage)));
                }
                if (!haveVoice) continue;
                if (line.voice != lineVoice) {
                    if (!synth->setVoice(line.voice) && !line.voice.empty())
                        log::warn("live-voice", "character voice unavailable, using the default voice");
                    lineVoice = line.voice;
                }
                // A little faster than normal, more when lines are waiting or late, so
                // the voice keeps pace with dialogue instead of drifting behind it.
                double rate = 1.1 + 0.15 * double(std::min<size_t>(stillWaiting, 2));
                if (busy) rate += 0.1;
                if (age > std::chrono::milliseconds(1500)) rate += 0.15;
                // The character's own loudness (0..500 %) and, when on, the level that
                // evens out the voices; both on top of the overall voice volume.
                VoiceTune lineTune;
                const auto voiceId = parseVoiceKey(line.voice, lineTune);
                const auto gainFor = [&](std::optional<double> measured, bool partial) {
                    float gain = float(lineTune.gain);
                    if (!normalize.load()) return gain;
                    const auto known = voiceLevels.find(voiceId);
                    if (known != voiceLevels.end())
                        measured = measured ? (partial ? (*measured + known->second) / 2 : *measured) : known->second;
                    return measured ? gain * speechlevel::normalizeGain(*measured) : gain;
                };
                const auto remember = [&](const std::vector<uint8_t>& format, const std::vector<uint8_t>& raw) {
                    const auto level = speechlevel::loudnessDb(format, raw.data(), raw.size());
                    if (!level) return;
                    if (voiceLevels.size() > 256) voiceLevels.clear();
                    const auto [at, added] = voiceLevels.try_emplace(voiceId, *level);
                    if (!added) at->second = 0.7 * at->second + 0.3 * *level;
                };
                // To the player; false when the line was cancelled meanwhile.
                const auto hand = [&](std::shared_ptr<LineAudio> audio) {
                    {
                        std::lock_guard lock(mutex);
                        if (generation.load() != lineGeneration) return false;
                        ready.push_back({std::move(audio), lineGeneration});
                        if (!player.joinable()) player = std::thread([this] { playLoop(); });
                    }
                    playWake.notify_one();
                    return true;
                };
                const double lineRate = std::min(rate, 1.6);
                if (synth->streams()) {
                    // Played once a little is buffered (enough to level it and to
                    // ride out network hiccups); the rest is added as it arrives.
                    auto audio = std::make_shared<LineAudio>();
                    std::vector<uint8_t> format, raw, head, carry;
                    size_t prebuffer = 0, frameBytes = 0;
                    float gain = 1.0f;
                    bool handed = false, dropped = false;
                    const auto release = [&] {
                        gain = gainFor(speechlevel::loudnessDb(format, head.data(), head.size()), true);
                        speechlevel::applyGain(format, head.data(), head.size(), gain);
                        audio->format = format;
                        audio->pcm = std::move(head);
                        head.clear();
                        handed = hand(audio);
                        dropped = !handed;
                    };
                    const bool ok = synth->synthesizeStream(line.text, lineRate,
                        [&](const std::vector<uint8_t>& f, const uint8_t* data, size_t bytes) {
                            if (dropped || generation.load() != lineGeneration) return false;
                            if (format.empty()) {
                                if (f.size() < sizeof(WAVEFORMATEX)) return false;
                                format = f;
                                const auto* wf = reinterpret_cast<const WAVEFORMATEX*>(format.data());
                                frameBytes = std::max<size_t>(1, wf->nBlockAlign);
                                prebuffer = size_t(wf->nAvgBytesPerSec * 0.35) / frameBytes * frameBytes;
                            }
                            // Whole frames only: network pieces may split a sample.
                            carry.insert(carry.end(), data, data + bytes);
                            const size_t whole = carry.size() / frameBytes * frameBytes;
                            if (!whole) return true;
                            std::vector<uint8_t> piece(carry.begin(), carry.begin() + whole);
                            carry.erase(carry.begin(), carry.begin() + whole);
                            raw.insert(raw.end(), piece.begin(), piece.end());
                            if (!handed) {
                                head.insert(head.end(), piece.begin(), piece.end());
                                if (head.size() >= prebuffer) release();
                                return !dropped;
                            }
                            speechlevel::applyGain(format, piece.data(), piece.size(), gain);
                            {
                                std::lock_guard lock(audio->mutex);
                                audio->pcm.insert(audio->pcm.end(), piece.begin(), piece.end());
                            }
                            audio->more.notify_all();
                            return true;
                        });
                    if (!handed && !dropped && !head.empty()) release();
                    {
                        std::lock_guard lock(audio->mutex);
                        audio->done = true;
                    }
                    audio->more.notify_all();
                    if (!format.empty() && !raw.empty()) remember(format, raw);
                    if (!handed && !dropped && generation.load() == lineGeneration && (!ok || raw.empty()))
                        log::warn("live-voice", "speech synthesis returned no audio");
                    continue;
                }
                auto synthesized = synth->synthesize(line.text, lineRate);
                if (generation.load() != lineGeneration) continue;
                if (!synthesized) { log::warn("live-voice", "speech synthesis returned no audio"); continue; }
                remember(synthesized->format, synthesized->pcm);
                const float gain = gainFor(speechlevel::loudnessDb(synthesized->format, synthesized->pcm.data(),
                                                                   synthesized->pcm.size()), false);
                speechlevel::applyGain(synthesized->format, synthesized->pcm.data(), synthesized->pcm.size(), gain);
                auto audio = std::make_shared<LineAudio>();
                audio->format = std::move(synthesized->format);
                audio->pcm = std::move(synthesized->pcm);
                audio->done = true;
                hand(std::move(audio));
            } catch (const winrt::hresult_error& e) {
                log::warn("live-voice", std::format("speech synthesis failed hr=0x{:08x} {}", uint32_t(e.code()),
                    winrt::to_string(e.message())));
            } catch (...) {
                log::warn("live-voice", "speech synthesis failed");
            }
        }
        synth.reset();
        std::lock_guard lock(mutex);
        setSpeaking(false);
    }

    // One short-lived shared stream per line: the default output may change
    // between lines (headset plugged in), and opening it costs a few ms.
    void play(const std::shared_ptr<LineAudio>& audio, uint64_t lineGeneration) {
        ComPtr<IMMDeviceEnumerator> devices;
        ComPtr<IMMDevice> device;
        ComPtr<IAudioClient> client;
        ComPtr<IAudioRenderClient> render;
        ComPtr<IAudioStreamVolume> streamVolume;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices))) ||
            FAILED(devices->GetDefaultAudioEndpoint(eRender, eConsole, &device)) ||
            FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client))) {
            log::warn("live-voice", "no default audio output");
            return;
        }
        if (!audio || audio->format.size() < sizeof(WAVEFORMATEX)) return;
        const auto* format = reinterpret_cast<const WAVEFORMATEX*>(audio->format.data());
        constexpr REFERENCE_TIME kBuffer = 2'000'000; // 200 ms
        const HRESULT init = client->Initialize(AUDCLNT_SHAREMODE_SHARED,
            AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, kBuffer, 0, format, nullptr);
        UINT32 bufferFrames = 0;
        if (FAILED(init) || FAILED(client->GetBufferSize(&bufferFrames)) ||
            FAILED(client->GetService(IID_PPV_ARGS(&render)))) {
            log::warn("live-voice", std::format("audio output init failed hr=0x{:08x}", uint32_t(init)));
            return;
        }
        const UINT32 frameBytes = format->nBlockAlign;
        if (!frameBytes) return;
        float appliedVolume = -1.0f;
        UINT32 channels = 0;
        if (SUCCEEDED(client->GetService(IID_PPV_ARGS(&streamVolume)))) streamVolume->GetChannelCount(&channels);
        auto applyVolume = [&] {
            const float wanted = std::clamp(volume.load(), 0.0f, 1.0f);
            if (!streamVolume || !channels || wanted == appliedVolume) return;
            std::vector<float> levels(channels, wanted);
            streamVolume->SetAllVolumes(channels, levels.data());
            appliedVolume = wanted;
        };
        applyVolume();
        UINT32 written = 0;
        bool started = false;
        while (generation.load() == lineGeneration) {
            // A streamed line grows while it plays: wait briefly for more.
            UINT32 available = 0;
            {
                std::unique_lock lock(audio->mutex);
                available = UINT32(audio->pcm.size() / frameBytes);
                if (written >= available) {
                    if (audio->done) break;
                    audio->more.wait_for(lock, std::chrono::milliseconds(10));
                    continue;
                }
            }
            UINT32 padding = 0;
            if (FAILED(client->GetCurrentPadding(&padding))) break;
            const UINT32 frames = std::min(bufferFrames - padding, available - written);
            if (frames) {
                BYTE* data = nullptr;
                if (FAILED(render->GetBuffer(frames, &data))) break;
                {
                    std::lock_guard lock(audio->mutex);
                    std::memcpy(data, audio->pcm.data() + size_t(written) * frameBytes, size_t(frames) * frameBytes);
                }
                render->ReleaseBuffer(frames, 0);
                written += frames;
            }
            if (!started) { client->Start(); started = true; }
            applyVolume();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        // Let the tail play out unless the line was cancelled.
        for (int i = 0; i < 100 && started && generation.load() == lineGeneration; ++i) {
            UINT32 padding = 0;
            if (FAILED(client->GetCurrentPadding(&padding)) || !padding) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        if (started) client->Stop();
    }
};

struct SpeechVoice::Impl {
    SynthFactory factory;
    SpeakingChanged onSpeaking;
    std::mutex mutex; // lanes and the settings new lanes start with
    std::vector<std::unique_ptr<SpeechLane>> lanes;
    size_t lastLane = 0;
    std::wstring language;
    float volume = 1.0f;
    bool normalize = false, stop = false;
    // Lanes speaking now; only taken from a lane's own lock, never the other way.
    std::mutex speakingMutex;
    int speakingLanes = 0;

    void laneSpeaking(bool value) {
        std::lock_guard lock(speakingMutex);
        const bool before = speakingLanes > 0;
        speakingLanes = std::max(0, speakingLanes + (value ? 1 : -1));
        if (before != (speakingLanes > 0) && onSpeaking) onSpeaking(speakingLanes > 0);
    }
    // Under mutex.
    size_t addLane() {
        auto lane = std::make_unique<SpeechLane>();
        lane->factory = factory;
        lane->onSpeaking = [this](bool value) { laneSpeaking(value); };
        lane->language = language;
        lane->volume = volume;
        lane->normalize = normalize;
        lanes.push_back(std::move(lane));
        return lanes.size() - 1;
    }
    // Under mutex: where a line goes. The character already speaking keeps
    // their lane (no one talks over themself); a line said while another
    // character's line is still on screen gets a free lane; any other line
    // follows the previous one.
    size_t laneFor(const std::wstring& channel, bool together) {
        if (!channel.empty())
            for (size_t i = 0; i < lanes.size(); ++i) {
                std::lock_guard lock(lanes[i]->mutex);
                if (lanes[i]->channel == channel && lanes[i]->busy()) return i;
            }
        if (!together && lastLane < lanes.size()) return lastLane;
        for (size_t i = 0; i < lanes.size(); ++i) {
            std::lock_guard lock(lanes[i]->mutex);
            if (!lanes[i]->busy()) return i;
        }
        if (lanes.size() < kMaxLanes) return addLane();
        size_t best = lastLane, least = SIZE_MAX;
        for (size_t i = 0; i < lanes.size(); ++i) {
            std::lock_guard lock(lanes[i]->mutex);
            if (lanes[i]->load() < least) least = lanes[i]->load(), best = i;
        }
        return best;
    }
};

SpeechVoice::SpeechVoice(SynthFactory factory, SpeakingChanged onSpeaking) : p_(std::make_unique<Impl>()) {
    p_->factory = std::move(factory);
    p_->onSpeaking = std::move(onSpeaking);
}

SpeechVoice::~SpeechVoice() {
    std::vector<std::unique_ptr<SpeechLane>> lanes;
    {
        std::lock_guard lock(p_->mutex);
        p_->stop = true;
        lanes = std::move(p_->lanes);
    }
    lanes.clear(); // each lane joins its threads
}

std::wstring SpeechVoice::windowsVoiceNameFor(const std::wstring& language) {
    try {
        const auto voice = findVoice(language);
        return voice ? std::wstring(voice->DisplayName()) : std::wstring{};
    } catch (...) {
        return {};
    }
}

void SpeechVoice::setLanguage(std::wstring language) {
    std::lock_guard lock(p_->mutex);
    p_->language = language;
    for (auto& lane : p_->lanes) {
        std::lock_guard laneLock(lane->mutex);
        lane->language = language;
    }
}

void SpeechVoice::setVolume(float volume) {
    std::lock_guard lock(p_->mutex);
    p_->volume = std::clamp(volume, 0.0f, 1.0f);
    for (auto& lane : p_->lanes) lane->volume = p_->volume;
}

void SpeechVoice::setNormalize(bool on) {
    std::lock_guard lock(p_->mutex);
    p_->normalize = on;
    for (auto& lane : p_->lanes) lane->normalize = on;
}

namespace speechlevel {
std::optional<double> loudnessDb(const std::vector<uint8_t>& format, const uint8_t* pcm, size_t bytes) {
    const int kind = sampleKind(format);
    if (!kind || !pcm) return std::nullopt;
    const auto* f = reinterpret_cast<const WAVEFORMATEX*>(format.data());
    const size_t sampleBytes = size_t(kind / 8);
    const size_t count = bytes / sampleBytes;
    const size_t block = std::max<size_t>(1, size_t(f->nSamplesPerSec) * std::max<WORD>(1, f->nChannels) / 50);
    const auto sample = [&](size_t i) {
        if (kind == 16) {
            int16_t v;
            std::memcpy(&v, pcm + i * 2, 2);
            return double(v) / 32768.0;
        }
        float v;
        std::memcpy(&v, pcm + i * 4, 4);
        return std::isfinite(v) ? double(v) : 0.0;
    };
    // Pauses between words do not make a voice sound quieter: only blocks
    // above the gate count.
    constexpr double gate = 1e-5; // -50 dBFS
    double sum = 0;
    size_t active = 0;
    for (size_t at = 0; at + block <= count; at += block) {
        double power = 0;
        for (size_t i = at; i < at + block; ++i) power += sample(i) * sample(i);
        power /= double(block);
        if (power > gate) { sum += power; ++active; }
    }
    if (!active) return std::nullopt;
    return 10.0 * std::log10(sum / double(active));
}

float normalizeGain(double level) {
    if (!std::isfinite(level)) return 1.0f;
    return float(std::clamp(std::pow(10.0, (kTargetDb - level) / 20.0), 0.5, 4.0));
}

void applyGain(const std::vector<uint8_t>& format, uint8_t* pcm, size_t bytes, float gain) {
    const int kind = sampleKind(format);
    if (!kind || !pcm || std::abs(gain - 1.0f) < 0.005f) return;
    // Louder than recorded: peaks bend under full scale instead of clipping.
    constexpr float knee = 0.8f;
    const auto shape = [gain](float x) {
        x *= gain;
        if (gain <= 1.0f) return x;
        const float a = std::abs(x);
        if (a <= knee) return x;
        return std::copysign(knee + (1.0f - knee) * std::tanh((a - knee) / (1.0f - knee)), x);
    };
    if (kind == 16) {
        for (size_t i = 0; i + 2 <= bytes; i += 2) {
            int16_t v;
            std::memcpy(&v, pcm + i, 2);
            v = int16_t(std::clamp(std::lround(shape(float(v) / 32768.0f) * 32767.0f), -32768L, 32767L));
            std::memcpy(pcm + i, &v, 2);
        }
    } else {
        for (size_t i = 0; i + 4 <= bytes; i += 4) {
            float v;
            std::memcpy(&v, pcm + i, 4);
            v = std::clamp(shape(std::isfinite(v) ? v : 0.0f), -1.0f, 1.0f);
            std::memcpy(pcm + i, &v, 4);
        }
    }
}
} // namespace speechlevel

std::wstring voiceKey(const std::wstring& id, const VoiceTune& tune) {
    std::wstring extra;
    const auto add = [&](const wchar_t* name, double value) {
        extra += (extra.empty() ? L"#" : L"&") + std::wstring(name) + std::format(L"={:.2f}", value);
    };
    if (std::abs(tune.pitch - 1.0) >= 0.005) add(L"pitch", tune.pitch);
    if (std::abs(tune.rate - 1.0) >= 0.005) add(L"rate", tune.rate);
    if (tune.stability >= 0) add(L"stability", tune.stability);
    if (tune.style >= 0) add(L"style", tune.style);
    if (std::abs(tune.gain - 1.0) >= 0.005) add(L"gain", tune.gain);
    return id + extra;
}

std::wstring parseVoiceKey(const std::wstring& key, VoiceTune& tune) {
    tune = {};
    const auto at = key.find(L'#');
    if (at == std::wstring::npos) return key;
    const auto value = [](const std::wstring& text, double low, double high, double fallback) {
        const double v = std::wcstod(text.c_str(), nullptr);
        return std::isfinite(v) ? std::clamp(v, low, high) : fallback;
    };
    for (size_t from = at + 1; from < key.size();) {
        auto end = key.find(L'&', from);
        if (end == std::wstring::npos) end = key.size();
        const auto item = key.substr(from, end - from);
        const auto eq = item.find(L'=');
        if (eq != std::wstring::npos) {
            const auto name = item.substr(0, eq), text = item.substr(eq + 1);
            if (name == L"pitch") tune.pitch = value(text, 0.5, 1.5, 1.0);
            else if (name == L"rate") tune.rate = value(text, 0.5, 2.0, 1.0);
            else if (name == L"stability") tune.stability = value(text, 0.0, 1.0, -1.0);
            else if (name == L"style") tune.style = value(text, 0.0, 1.0, -1.0);
            else if (name == L"gain") tune.gain = value(text, 0.0, 5.0, 1.0);
        }
        from = end + 1;
    }
    return key.substr(0, at);
}

std::vector<VoiceChoice> SpeechVoice::windowsVoices(const std::wstring& language) {
    std::vector<VoiceChoice> out;
    try {
        const auto wanted = primary(lower(language));
        for (const auto& voice : SpeechSynthesizer::AllVoices()) {
            std::wstring tag(voice.Language());
            if (!wanted.empty() && primary(lower(tag)) != wanted) continue;
            out.push_back({std::wstring(voice.Id()), std::wstring(voice.DisplayName()), tag,
                           voice.Gender() == VoiceGender::Female ? 2 : 1});
        }
    } catch (...) {}
    return out;
}

void SpeechVoice::speak(std::wstring text, std::wstring voice, bool interrupt, std::wstring channel, bool together) {
    if (text.empty()) return;
    if (text.size() > kMaxTextChars) text.resize(kMaxTextChars);
    SpeechLane* lane = nullptr;
    {
        std::lock_guard lock(p_->mutex);
        if (p_->stop) return;
        if (interrupt)
            // A new line on screen: what is still being said is cut.
            for (auto& each : p_->lanes) {
                std::lock_guard laneLock(each->mutex);
                if (each->busy()) each->cut();
            }
        p_->lastLane = p_->laneFor(channel, together);
        lane = p_->lanes[p_->lastLane].get();
        std::lock_guard laneLock(lane->mutex);
        lane->channel = std::move(channel);
        lane->push({std::move(text), Clock::now(), std::move(voice)});
    }
    // Lanes go only with the SpeechVoice, which is not destroyed during speak().
    lane->wake.notify_one();
}

void SpeechVoice::cancel() {
    std::lock_guard lock(p_->mutex);
    for (auto& lane : p_->lanes) {
        std::lock_guard laneLock(lane->mutex);
        lane->cut();
    }
}

} // namespace veyra::ui
