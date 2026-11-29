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

struct SpeechVoice::Impl {
    struct Line {
        std::wstring text;
        Clock::time_point queuedAt;
        std::wstring voice;
    };

    // A synthesized line waiting for the player.
    struct Ready {
        SpeechAudio audio;
        uint64_t generation = 0;
    };

    SynthFactory factory;
    SpeakingChanged onSpeaking;
    std::mutex mutex;
    std::condition_variable wake, playWake;
    std::deque<Line> waiting;
    std::deque<Ready> ready; // at most one: the next line is made while this one plays
    std::wstring language;
    std::atomic<float> volume{1.0f};
    std::atomic<uint64_t> generation{0};
    bool stop = false, speaking = false, playing = false;
    std::thread worker, player;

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
                settle();
                // One line ahead of the player at most.
                wake.wait(lock, [this] { return stop || (!waiting.empty() && ready.empty()); });
                if (stop) break;
                line = std::move(waiting.front());
                waiting.pop_front();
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
                const auto audio = synth->synthesize(line.text, std::min(rate, 1.6));
                if (generation.load() != lineGeneration) continue;
                if (!audio) { log::warn("live-voice", "speech synthesis returned no audio"); continue; }
                {
                    std::lock_guard lock(mutex);
                    if (generation.load() != lineGeneration) continue;
                    ready.push_back({std::move(*audio), lineGeneration});
                    if (!player.joinable()) player = std::thread([this] { playLoop(); });
                }
                playWake.notify_one();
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
    void play(const SpeechAudio& audio, uint64_t lineGeneration) {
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
        const auto* format = reinterpret_cast<const WAVEFORMATEX*>(audio.format.data());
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
        const UINT32 totalFrames = UINT32(audio.pcm.size() / frameBytes);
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
        while (written < totalFrames && generation.load() == lineGeneration) {
            UINT32 padding = 0;
            if (FAILED(client->GetCurrentPadding(&padding))) break;
            const UINT32 frames = std::min(bufferFrames - padding, totalFrames - written);
            if (frames) {
                BYTE* data = nullptr;
                if (FAILED(render->GetBuffer(frames, &data))) break;
                std::memcpy(data, audio.pcm.data() + size_t(written) * frameBytes, size_t(frames) * frameBytes);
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

SpeechVoice::SpeechVoice(SynthFactory factory, SpeakingChanged onSpeaking) : p_(std::make_unique<Impl>()) {
    p_->factory = std::move(factory);
    p_->onSpeaking = std::move(onSpeaking);
}

SpeechVoice::~SpeechVoice() {
    {
        std::lock_guard lock(p_->mutex);
        p_->stop = true;
        p_->waiting.clear();
        p_->ready.clear();
        ++p_->generation;
    }
    p_->wake.notify_all();
    p_->playWake.notify_all();
    if (p_->worker.joinable()) p_->worker.join();
    // The worker starts the player under the lock; it has stopped by now.
    if (p_->player.joinable()) p_->player.join();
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
    p_->language = std::move(language);
}

void SpeechVoice::setVolume(float volume) { p_->volume = std::clamp(volume, 0.0f, 1.0f); }

std::wstring voiceKey(const std::wstring& id, const VoiceTune& tune) {
    std::wstring extra;
    const auto add = [&](const wchar_t* name, double value) {
        extra += (extra.empty() ? L"#" : L"&") + std::wstring(name) + std::format(L"={:.2f}", value);
    };
    if (std::abs(tune.pitch - 1.0) >= 0.005) add(L"pitch", tune.pitch);
    if (std::abs(tune.rate - 1.0) >= 0.005) add(L"rate", tune.rate);
    if (tune.stability >= 0) add(L"stability", tune.stability);
    if (tune.style >= 0) add(L"style", tune.style);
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

void SpeechVoice::speak(std::wstring text, std::wstring voice, bool interrupt) {
    if (text.empty()) return;
    if (text.size() > kMaxTextChars) text.resize(kMaxTextChars);
    {
        std::lock_guard lock(p_->mutex);
        if (p_->stop) return;
        if (interrupt && (p_->playing || !p_->ready.empty() || !p_->waiting.empty())) {
            // A new line on screen: what is still being said is cut.
            p_->waiting.clear();
            p_->ready.clear();
            ++p_->generation;
        }
        while (p_->waiting.size() >= kMaxWaiting) p_->waiting.pop_front();
        p_->waiting.push_back({std::move(text), Clock::now(), std::move(voice)});
        if (!p_->worker.joinable()) p_->worker = std::thread([impl = p_.get()] { impl->run(); });
    }
    p_->wake.notify_one();
}

void SpeechVoice::cancel() {
    std::lock_guard lock(p_->mutex);
    p_->waiting.clear();
    p_->ready.clear();
    ++p_->generation;
}

} // namespace veyra::ui
