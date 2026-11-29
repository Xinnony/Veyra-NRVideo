// SPDX-License-Identifier: GPL-3.0-only
#include "TtsWorker.h"
#include "AsrModels.h"
#include "SpeechVoice.h"
// The 1.x header on purpose: its TTS structs differ from the 2.x one used by
// AsrWorker, and this process loads the 1.x runtime (see AsrModels.cpp).
#include "../../third_party/sherpa-onnx-1.13/c-api.h"

#include <QByteArray>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <windows.h>
#include <mmreg.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#include <iostream>
#include <mutex>
#include <string>

namespace veyra::ui::tts {
namespace {

#define VEYRA_TTS_SYMBOLS(F) \
    F(SherpaOnnxGetVersionStr) \
    F(SherpaOnnxCreateOfflineTts) \
    F(SherpaOnnxDestroyOfflineTts) \
    F(SherpaOnnxOfflineTtsGenerate) \
    F(SherpaOnnxDestroyOfflineTtsGeneratedAudio)

struct Runtime {
    HMODULE module = nullptr;
#define DECLARE(name) decltype(&::name) name = nullptr;
    VEYRA_TTS_SYMBOLS(DECLARE)
#undef DECLARE
    ~Runtime() { if (module) FreeLibrary(module); }

    bool load(const QString& path) {
        module = LoadLibraryExW(QDir::toNativeSeparators(path).toStdWString().c_str(), nullptr,
            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!module) return false;
#define BIND(name) name = reinterpret_cast<decltype(name)>(GetProcAddress(module, #name)); if (!name) return false;
        VEYRA_TTS_SYMBOLS(BIND)
#undef BIND
        return QByteArrayView(SherpaOnnxGetVersionStr()) == asr::piperRuntimeVersion();
    }
};
#undef VEYRA_TTS_SYMBOLS

std::mutex outputMutex;
void writeLine(const QJsonObject& object) {
    const auto line = QJsonDocument(object).toJson(QJsonDocument::Compact) + '\n';
    std::lock_guard lock(outputMutex);
    std::fwrite(line.constData(), 1, size_t(line.size()), stdout);
    std::fflush(stdout);
}

// The Piper models of this process: the base voice, loaded at start, and the
// extra voices, each loaded the first time a character uses it.
class PiperModels {
public:
    PiperModels(const Runtime& runtime, QString folder, int threads)
        : runtime_(runtime), folder_(std::move(folder)), threads_(threads) {}
    ~PiperModels() {
        for (auto* tts : models_)
            if (tts) runtime_.SherpaOnnxDestroyOfflineTts(tts);
    }
    // asset: -1 for the base voice.
    const SherpaOnnxOfflineTts* get(int asset) {
        const size_t slot = size_t(asset + 1);
        if (slot >= models_.size()) return nullptr;
        if (models_[slot] || tried_[slot]) return models_[slot];
        tried_[slot] = true;
        const auto base = asr::piperAssets()[1];
        const ModelAsset& source = asset < 0 ? base : asr::piperVoiceAssets()[size_t(asset)];
        // Extra voices are checked here, when first used, not at start-up.
        if (asset >= 0 && !ModelAssets::verify(folder_, source, true)) {
            writeLine({{"error", QStringLiteral("voice-verification")}, {"voice", asset}});
            return nullptr;
        }
        const QDir dir(ModelAssets::path(folder_, source));
        const auto model = dir.filePath(QString::fromLatin1(source.members[0].name)).toUtf8();
        const auto tokens = dir.filePath(QString::fromLatin1(source.members[1].name)).toUtf8();
        const auto data = QDir(ModelAssets::path(folder_, base)).filePath(QStringLiteral("espeak-ng-data")).toUtf8();
        SherpaOnnxOfflineTtsConfig config{};
        config.model.vits.model = model.constData();
        config.model.vits.tokens = tokens.constData();
        config.model.vits.data_dir = data.constData();
        config.model.num_threads = threads_;
        config.model.provider = "cpu";
        config.max_num_sentences = 1;
        models_[slot] = runtime_.SherpaOnnxCreateOfflineTts(&config);
        if (!models_[slot]) writeLine({{"error", QStringLiteral("model-load")}, {"voice", asset}});
        return models_[slot];
    }
private:
    const Runtime& runtime_;
    const QString folder_;
    const int threads_;
    std::vector<const SherpaOnnxOfflineTts*> models_ = std::vector<const SherpaOnnxOfflineTts*>(asr::piperVoiceAssets().size() + 1);
    std::vector<bool> tried_ = std::vector<bool>(asr::piperVoiceAssets().size() + 1);
};

// Piper (VITS) through sherpa-onnx: espeak-ng phonemes, then the ONNX model.
// Mono float samples at the model rate, played by SpeechVoice as IEEE float.
// Voice keys: a PiperVoiceInfo id ("upmc:1") with an optional tuning. Pitch is
// made by declaring a different sample rate, with the speed compensated.
class PiperSynth final : public SpeechSynth {
public:
    PiperSynth(const Runtime& runtime, PiperModels& models) : runtime_(runtime), models_(models) {}
    bool setLanguage(const std::wstring& language) override {
        // The installed voices are French; other languages fall back to Windows upstream.
        return language.substr(0, language.find(L'-')) == L"fr" && models_.get(-1);
    }
    bool setVoice(const std::wstring& key) override {
        const auto id = QString::fromStdWString(parseVoiceKey(key, tune_)).toStdString();
        const auto* voice = id.empty() ? nullptr : asr::piperVoice(id);
        asset_ = voice ? voice->asset : -1;
        speaker_ = voice ? voice->speaker : 0;
        return id.empty() || (voice && models_.get(asset_));
    }
    std::optional<SpeechAudio> synthesize(const std::wstring& text, double rate) override {
        const auto* tts = models_.get(asset_);
        if (!tts) tts = models_.get(-1), speaker_ = 0;
        if (!tts) return std::nullopt;
        const double pitch = std::clamp(tune_.pitch, 0.5, 1.5);
        const auto utf8 = QString::fromStdWString(text).toUtf8();
        const auto* audio = runtime_.SherpaOnnxOfflineTtsGenerate(tts, utf8.constData(), speaker_,
            float(std::clamp(rate * tune_.rate / pitch, 0.4, 3.0)));
        if (!audio) return std::nullopt;
        SpeechAudio out;
        if (audio->n > 0 && audio->sample_rate > 0) {
            WAVEFORMATEX format{};
            format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
            format.nChannels = 1;
            format.nSamplesPerSec = DWORD(std::lround(audio->sample_rate * pitch));
            format.wBitsPerSample = 32;
            format.nBlockAlign = 4;
            format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;
            const auto* raw = reinterpret_cast<const uint8_t*>(&format);
            out.format.assign(raw, raw + sizeof(format));
            const auto* samples = reinterpret_cast<const uint8_t*>(audio->samples);
            out.pcm.assign(samples, samples + size_t(audio->n) * sizeof(float));
        }
        runtime_.SherpaOnnxDestroyOfflineTtsGeneratedAudio(audio);
        if (out.pcm.empty()) return std::nullopt;
        return out;
    }
private:
    const Runtime& runtime_;
    PiperModels& models_;
    VoiceTune tune_;
    int asset_ = -1, speaker_ = 0;
};

int fail(const char* reason, unsigned long code = 0) {
    writeLine({{"error", QString::fromLatin1(reason)}, {"code", qint64(code)}});
    return 2;
}
} // namespace

int runWorker() {
    std::string line;
    if (!std::getline(std::cin, line)) return 2;
    const auto config = QJsonDocument::fromJson(QByteArray::fromStdString(line)).object();
    const QString folder = config.value(QStringLiteral("folder")).toString();
    const int threads = std::clamp(config.value(QStringLiteral("threads")).toInt(2), 1, 4);
    const auto bundle = asr::piperAssets();
    if (!QDir::isAbsolutePath(folder) || !std::ranges::all_of(bundle, [&](const ModelAsset& asset) {
            return ModelAssets::verify(folder, asset, true);
        }))
        return fail("asset-verification");

    Runtime runtime;
    const QDir runtimeDir(ModelAssets::path(folder, bundle[0]));
    if (!runtime.load(runtimeDir.filePath(QStringLiteral("sherpa-onnx-c-api.dll"))))
        return fail("runtime-load", GetLastError());

    PiperModels models(runtime, folder, threads);
    if (!models.get(-1)) return fail("model-load");

    int code = 0;
    {
        SpeechVoice voice([&runtime, &models] { return std::make_unique<PiperSynth>(runtime, models); },
                          [](bool speaking) { writeLine({{"speaking", speaking}}); });
        voice.setLanguage(L"fr");
        writeLine({{"ready", true}});
        while (std::getline(std::cin, line)) {
            const auto message = QJsonDocument::fromJson(QByteArray::fromStdString(line)).object();
            if (message.contains(QStringLiteral("speak")))
                voice.speak(message.value(QStringLiteral("speak")).toString().toStdWString(),
                            message.value(QStringLiteral("voice")).toString().left(200).toStdWString(),
                            message.value(QStringLiteral("interrupt")).toBool());
            else if (message.contains(QStringLiteral("cancel")))
                voice.cancel();
            else if (message.contains(QStringLiteral("volume")))
                voice.setVolume(float(message.value(QStringLiteral("volume")).toDouble(1.0)));
        }
    } // joins the voice threads before the models go away
    return code;
}

} // namespace veyra::ui::tts
