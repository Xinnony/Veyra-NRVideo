// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "TranslationAssets.h"

#include <string_view>

namespace veyra::ui {
namespace asr {

inline constexpr int sampleRate = 16000;
inline constexpr int inputRate = 48000;
inline constexpr int modelCount = 2;

enum Model { Parakeet, Whisper };
QString root(const QString& dataDirectory);
std::span<const ModelAsset> assets(int model);
// [0] sherpa-onnx 1.x runtime, [1] Piper French voice, for reading translations
// aloud (same root folder as ASR, separate runtime).
std::span<const ModelAsset> piperAssets();
const char* piperRuntimeVersion();
// Optional extra French Piper voices (one download): upmc (Jessica, Pierre),
// gilles and tom. They use the phoneme data of the base voice.
std::span<const ModelAsset> piperVoiceAssets();
// The two optional downloads: [0] Jessica, Pierre, Gilles, Tom; [1] Tjiho 1-2.
// Subranges of piperVoiceAssets().
inline constexpr size_t piperPackCount = 2;
std::span<const ModelAsset> piperVoicePack(size_t pack);

// Every Piper voice a character can get. asset: index in piperVoiceAssets(),
// -1 for the base voice; speaker: id inside a multi-speaker model.
struct PiperVoiceInfo {
    const char* id;
    const char* name;
    int gender; // 1 man, 2 woman
    int asset;
    int speaker;
    const char* licence;
    // Which optional download the voice comes in (-1: the base voice).
    int pack() const { return asset < 0 ? -1 : asset < 3 ? 0 : 1; }
};
std::span<const PiperVoiceInfo> piperVoices();
const PiperVoiceInfo* piperVoice(std::string_view id);
// Optional speaker-embedding model (per-character voices); recognition works without it.
const ModelAsset& speakerAsset();
std::span<const ModelAsset> speakerAssets();
const ModelAsset* installedRuntime(const QString& folder, bool contents);
bool verify(const QString& root, int model, bool contents);
QString whisperLanguage(const QString& language);

}
}
