// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ElevenLabs text-to-speech for reading translations aloud. Only the translated
// text of each line is sent (never the programme audio); the reply is raw PCM
// played by SpeechVoice like the local voices. The API key lives in the Windows
// Credential Manager of the current user, never in Veyra's settings files.
#include "SpeechVoice.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>

namespace veyra::ui::elevenlabs {

inline constexpr auto host = L"api.elevenlabs.io";
// Low-latency multilingual model (same price and latency as Flash v2.5); French is supported.
inline constexpr auto model = "eleven_v4_turbo";

// What the speech threads had read by ElevenLabs since Veyra started: the
// lines the service accepted and their characters (every lane and voice adds
// to the same counter). The credits they cost come from the account itself.
struct Usage {
    std::atomic<int64_t> characters{0};
    std::atomic<int64_t> lines{0};
};

// key: the user's API key. defaultVoice: voice_id for lines without a character voice.
// usage: counts the lines sent (may be null).
std::unique_ptr<SpeechSynth> makeSynth(std::string key, std::wstring defaultVoice, std::shared_ptr<Usage> usage = {});

std::string loadKey();
bool saveKey(const std::string& key);
void forgetKey();

}
