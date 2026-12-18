// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Reads translated captions aloud.
//
// SpeechVoice owns the queue, the pacing policy and the playback: each line is
// synthesized by a SpeechSynth on the voice thread and played on its own
// shared-mode WASAPI stream to the default output. That stream is not the
// AudioRenderer, so the voice never reaches the recording tap that feeds
// speech recognition (no feedback loop) and never shifts the A/V clock.
//
// Two synths exist: the Windows one (Windows.Media.SpeechSynthesis, OneCore
// voices, in this process) and Piper (sherpa-onnx, in the --tts-worker process
// because onnxruntime.dll must not be loaded next to the player's own).
//
// Plain C++ on purpose: WinRT headers stay out of Qt translation units.
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace veyra::ui {

struct SpeechAudio {
    std::vector<uint8_t> format; // WAVEFORMATEX (+ extension), any PCM or IEEE float layout
    std::vector<uint8_t> pcm;
};

class SpeechSynth {
public:
    virtual ~SpeechSynth() = default;
    // False when no voice exists for this BCP-47 language.
    virtual bool setLanguage(const std::wstring& language) = 0;
    // A specific voice of this engine for the next lines (engine-defined key);
    // empty = the language's default voice. False keeps the language default.
    virtual bool setVoice(const std::wstring& voice) { return voice.empty(); }
    // rate: 1 = normal speed.
    virtual std::optional<SpeechAudio> synthesize(const std::wstring& text, double rate) = 0;
    // Engines that deliver audio while it is made (ElevenLabs over the network)
    // stream it instead: chunk gets the format and each piece of samples as it
    // arrives; it returns false when the line is no longer wanted. False when
    // nothing usable came.
    using Chunk = std::function<bool(const std::vector<uint8_t>& format, const uint8_t* pcm, size_t bytes)>;
    virtual bool streams() const { return false; }
    virtual bool synthesizeStream(const std::wstring&, double, const Chunk&) { return false; }
};

// Loudness of synthesized speech, to even out voices that come out quieter or
// louder than others (cloned voices are often quieter than library ones).
namespace speechlevel {
// The level voices are brought to, in dBFS (power of the spoken parts).
inline constexpr double kTargetDb = -18.0;
// Power of the 20 ms blocks louder than -50 dBFS, in dBFS; none when silent or
// in a sample format other than 16-bit PCM or 32-bit float.
std::optional<double> loudnessDb(const std::vector<uint8_t>& format, const uint8_t* pcm, size_t bytes);
// The gain bringing that level to the target, limited to 0.5..4 (-6..+12 dB).
float normalizeGain(double loudnessDb);
// Scales the samples in place. Above 100 % a soft knee keeps peaks under full
// scale instead of hard clipping.
void applyGain(const std::vector<uint8_t>& format, uint8_t* pcm, size_t bytes, float gain);
} // namespace speechlevel

struct VoiceChoice {
    std::wstring id, name, language;
    int gender = 0; // 0 unknown, 1 male, 2 female (Windows voice metadata)
};

// How one character's voice is tuned, so characters sharing a voice still
// sound different. pitch: Windows only (0.5..1.5); rate: multiplies the reading
// speed; stability and style: ElevenLabs only, 0..1, below 0 = the voice's own;
// gain: every engine, 0..5 (500 %), applied to the samples before playback.
struct VoiceTune {
    double pitch = 1.0, rate = 1.0, stability = -1.0, style = -1.0, gain = 1.0;
    bool operator==(const VoiceTune&) const = default;
};
// A voice key with its tuning: "id#pitch=0.85&rate=1.10&stability=0.40&style=0.30&gain=2.00"
// (only what differs from the defaults). An empty id is the default voice.
std::wstring voiceKey(const std::wstring& id, const VoiceTune& tune);
// The id of a key; its tuning goes to tune.
std::wstring parseVoiceKey(const std::wstring& key, VoiceTune& tune);

// Built on the voice thread, which has joined the multi-threaded apartment.
std::unique_ptr<SpeechSynth> makeWindowsSynth();

class SpeechVoice {
public:
    // Called on the voice thread whenever playback starts or the queue runs dry.
    using SpeakingChanged = std::function<void(bool speaking)>;
    using SynthFactory = std::function<std::unique_ptr<SpeechSynth>()>;

    SpeechVoice(SynthFactory factory, SpeakingChanged onSpeaking);
    ~SpeechVoice();
    SpeechVoice(const SpeechVoice&) = delete;
    SpeechVoice& operator=(const SpeechVoice&) = delete;

    // Display name of the Windows voice used for a BCP-47 language
    // ("fr", "fr-FR", "zh-CN"...), empty when Windows has none installed.
    static std::wstring windowsVoiceNameFor(const std::wstring& language);
    // Installed Windows voices of a language (all when empty); id is a setVoice key.
    static std::vector<VoiceChoice> windowsVoices(const std::wstring& language);

    void setLanguage(std::wstring language);
    // 0..1, applied to the voice stream only.
    void setVolume(float volume);
    // Brings every voice to about the same loudness (speechlevel); off by default.
    void setNormalize(bool on);
    // Queues one line. While a line is playing the next one is synthesized and at
    // most two more wait; a newer line replaces the oldest waiting one, a late
    // line is skipped when newer ones wait, and backlog reads faster, so the
    // voice stays close to the picture. voice: engine-specific key (character
    // voice), empty for the default. interrupt: cut whatever is still being said.
    // channel: who says the line (a character's name, empty when unknown); a
    // character still speaking says their next line after the current one.
    // together: the line is said while another character's line is still on
    // screen, so it plays at once, over what is being said (up to three voices
    // at the same time) instead of waiting for it.
    void speak(std::wstring text, std::wstring voice = {}, bool interrupt = false,
               std::wstring channel = {}, bool together = false);
    // Drops everything queued and stops the line being played.
    void cancel();

private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};

} // namespace veyra::ui
