// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ElevenLabs text-to-speech for reading translations aloud. Only the translated
// text of each line is sent (never the programme audio); the reply is raw PCM
// played by SpeechVoice like the local voices. The API key lives in the Windows
// Credential Manager of the current user, never in Veyra's settings files.
#include "SpeechVoice.h"

#include <memory>
#include <string>

namespace veyra::ui::elevenlabs {

inline constexpr auto host = L"api.elevenlabs.io";
// Low-latency multilingual model (same price and latency as Flash v2.5); French is supported.
inline constexpr auto model = "eleven_v4_turbo";

// key: the user's API key. defaultVoice: voice_id for lines without a character voice.
std::unique_ptr<SpeechSynth> makeSynth(std::string key, std::wstring defaultVoice);

std::string loadKey();
bool saveKey(const std::string& key);
void forgetKey();

}
