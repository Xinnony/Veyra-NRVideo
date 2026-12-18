// SPDX-License-Identifier: GPL-3.0-only
#include "TtsWorker.h"
#include "AsrModels.h"
#include "SpeakerGender.h"
#include "SpeechVoice.h"
// The 1.x header on purpose: its TTS structs differ from the 2.x one used by
// AsrWorker, and this process loads the 1.x runtime (see AsrModels.cpp).
#include "../../third_party/sherpa-onnx-1.13/c-api.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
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
#include <stop_token>
#include <string>
#include <thread>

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
    // Held while a model is loaded or speaks: the voice thread and a
    // "measure" request may use the same model.
    std::mutex mutex;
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
        std::lock_guard lock(models_.mutex);
        // The installed voices are French; other languages fall back to Windows upstream.
        return language.substr(0, language.find(L'-')) == L"fr" && models_.get(-1);
    }
    bool setVoice(const std::wstring& key) override {
        std::lock_guard lock(models_.mutex);
        const auto id = QString::fromStdWString(parseVoiceKey(key, tune_)).toStdString();
        const auto* voice = id.empty() ? nullptr : asr::piperVoice(id);
        asset_ = voice ? voice->asset : -1;
        speaker_ = voice ? voice->speaker : 0;
        return id.empty() || (voice && models_.get(asset_));
    }
    std::optional<SpeechAudio> synthesize(const std::wstring& text, double rate) override {
        std::lock_guard lock(models_.mutex);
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

// Float mono at any rate -> 16 kHz 16-bit PCM WAV (linear resampling: enough for a check).
void saveWav16k(const SpeechAudio& audio, const QString& path) {
    const auto* format = reinterpret_cast<const WAVEFORMATEX*>(audio.format.data());
    const auto* in = reinterpret_cast<const float*>(audio.pcm.data());
    const size_t n = audio.pcm.size() / sizeof(float);
    if (!n || !format->nSamplesPerSec) return;
    const double step = double(format->nSamplesPerSec) / 16000.0;
    std::vector<int16_t> out(size_t(double(n) / step));
    for (size_t i = 0; i < out.size(); ++i) {
        const double at = double(i) * step;
        const size_t a = std::min(size_t(at), n - 1), b = std::min(a + 1, n - 1);
        const double v = in[a] + (in[b] - in[a]) * (at - double(a));
        out[i] = int16_t(std::lround(std::clamp(v, -1.0, 1.0) * 32767.0));
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) return;
    const uint32_t data = uint32_t(out.size() * 2);
    auto put32 = [&](uint32_t v) { file.write(reinterpret_cast<const char*>(&v), 4); };
    auto put16 = [&](uint16_t v) { file.write(reinterpret_cast<const char*>(&v), 2); };
    file.write("RIFF", 4); put32(36 + data); file.write("WAVEfmt ", 8); put32(16);
    put16(1); put16(1); put32(16000); put32(32000); put16(2); put16(16);
    file.write("data", 4); put32(data);
    file.write(reinterpret_cast<const char*>(out.data()), data);
}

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
        // {"preload":true}: the installed extra voices are loaded one by one in the
        // background, so the first line of a voice does not wait for its model.
        // Stopped (between two models) and joined before the voice and the models go.
        std::jthread preload;
        while (std::getline(std::cin, line)) {
            const auto message = QJsonDocument::fromJson(QByteArray::fromStdString(line)).object();
            if (message.contains(QStringLiteral("preload"))) {
                if (!preload.joinable())
                    preload = std::jthread([&models, folder](std::stop_token stop) {
                        const auto extra = asr::piperVoiceAssets();
                        for (size_t i = 0; i < extra.size() && !stop.stop_requested(); ++i) {
                            if (!ModelAssets::verify(folder, extra[i], false)) continue;
                            writeLine({{"loading", int(i)}});
                            bool ok = false;
                            {
                                std::lock_guard lock(models.mutex);
                                ok = models.get(int(i)) != nullptr;
                            }
                            writeLine({{"loaded", int(i)}, {"ok", ok}});
                        }
                        writeLine({{"preloaded", true}});
                    });
            }
            else if (message.contains(QStringLiteral("speak")))
                voice.speak(message.value(QStringLiteral("speak")).toString().toStdWString(),
                            message.value(QStringLiteral("voice")).toString().left(200).toStdWString(),
                            message.value(QStringLiteral("interrupt")).toBool(),
                            message.value(QStringLiteral("channel")).toString().left(80).toStdWString(),
                            message.value(QStringLiteral("together")).toBool());
            else if (message.contains(QStringLiteral("measure"))) {
                // The median pitch of a voice saying a line (gender of a voice, tests).
                const auto key = message.value(QStringLiteral("voice")).toString().left(200);
                PiperSynth synth(runtime, models);
                double hz = 0;
                if (synth.setVoice(key.toStdWString()))
                    if (const auto audio = synth.synthesize(message.value(QStringLiteral("measure")).toString().toStdWString(), 1.0)) {
                        const auto* format = reinterpret_cast<const WAVEFORMATEX*>(audio->format.data());
                        hz = gender::pitchHz(reinterpret_cast<const float*>(audio->pcm.data()), audio->pcm.size() / sizeof(float),
                                             int(format->nSamplesPerSec));
                    }
                // "wav": also saved as 16 kHz 16-bit mono (speech recognition checks).
                const auto wavPath = message.value(QStringLiteral("wav")).toString();
                if (!wavPath.isEmpty() && QDir::isAbsolutePath(wavPath))
                    if (const auto audio = synth.synthesize(message.value(QStringLiteral("measure")).toString().toStdWString(), 1.0))
                        saveWav16k(*audio, wavPath);
                writeLine({{"measured", key}, {"hz", hz}});
            }
            else if (message.contains(QStringLiteral("cancel")))
                voice.cancel();
            else if (message.contains(QStringLiteral("volume")))
                voice.setVolume(float(message.value(QStringLiteral("volume")).toDouble(1.0)));
            else if (message.contains(QStringLiteral("normalize")))
                voice.setNormalize(message.value(QStringLiteral("normalize")).toBool());
        }
    } // joins the voice threads before the models go away
    return code;
}

} // namespace veyra::ui::tts
