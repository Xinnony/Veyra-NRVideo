// SPDX-License-Identifier: GPL-3.0-only
#include "AsrModels.h"

#include <QDir>
#include <algorithm>

namespace veyra::ui::asr {
namespace {
constexpr ModelFile legacyRuntimeFiles[]{
    {"sherpa-onnx-c-api.dll", "6ec3f171edabd8778c698befc11e44b21e7c93651ad4e83733f742044564da88", 3257344},
    {"onnxruntime.dll", "9ab1e925c610b42410b1ebacc61306436282522221bf3b3c6ea5950d000d44be", 14203904},
    {"onnxruntime_providers_shared.dll", "3ef52275f70976fd0ac83f6a4e516cad045622851d5d4ce692f0926333cc8062", 10752},
};
constexpr ModelSource legacyRuntimeSources[]{
    {"https://gh-proxy.com/https://github.com/k2-fsa/sherpa-onnx/releases/download/v2.0.2/sherpa-onnx-v2.0.2-win-x64-shared-MD-MinSizeRel-no-tts-lib.tar.bz2"},
};
constexpr ModelAsset legacyRuntime{
    "runtime-2.0.2",
    "https://github.com/k2-fsa/sherpa-onnx/releases/download/v2.0.2/sherpa-onnx-v2.0.2-win-x64-shared-MD-MinSizeRel-no-tts-lib.tar.bz2",
    6071299, "fb3ef6cf2e65d03e44d3ff3ac5a8a1f3a1e2710416359f86d59525a1309bf8ce",
    legacyRuntimeFiles, "sherpa-onnx-v2.0.2-win-x64-shared-MD-MinSizeRel-no-tts-lib/lib/", 2, true, legacyRuntimeSources
};
constexpr ModelFile runtimeFiles[]{
    {"sherpa-onnx-c-api.dll", "5cdf6580abcf4c66683b0667f5a96192aa7ccb1e5f90a8139c2aee1f6cab96f2", 3939328},
    legacyRuntimeFiles[1],
    legacyRuntimeFiles[2],
};
constexpr ModelSource runtimeSources[]{
    {"https://gh-proxy.com/https://github.com/k2-fsa/sherpa-onnx/releases/download/v2.0.3/sherpa-onnx-v2.0.3-win-x64-shared-MD-MinSizeRel-no-tts-lib.tar.bz2"},
};
constexpr ModelAsset runtime{
    "runtime-2.0.3",
    "https://github.com/k2-fsa/sherpa-onnx/releases/download/v2.0.3/sherpa-onnx-v2.0.3-win-x64-shared-MD-MinSizeRel-no-tts-lib.tar.bz2",
    6405460, "cb2322080eb765f16b58deb25b5469fd02634fed23e71035c38ac0a27ce4b5c0",
    runtimeFiles, "sherpa-onnx-v2.0.3-win-x64-shared-MD-MinSizeRel-no-tts-lib/lib/", 2, true, runtimeSources
};
// This pinned upstream Silero V5 is also supported by sherpa-onnx's CPU VAD.
constexpr ModelSource vadSources[]{
    {"https://raw.githubusercontent.com/snakers4/silero-vad/5cd2ba54db059f961e7545d4f211b44f005a6dfb/files/silero_vad.onnx",
     false, 2313101, "6b99cbfd39246b6706f98ec13c7c50c6b299181f2474fa05cbc8046acc274396"},
    {"https://cdn.jsdelivr.net/gh/snakers4/silero-vad@5cd2ba54db059f961e7545d4f211b44f005a6dfb/files/silero_vad.onnx",
     false, 2313101, "6b99cbfd39246b6706f98ec13c7c50c6b299181f2474fa05cbc8046acc274396"},
};
constexpr ModelAsset vad{
    "silero_vad.onnx",
    "https://github.com/k2-fsa/sherpa-onnx/releases/download/asr-models/silero_vad.onnx",
    643854, "9e2449e1087496d8d4caba907f23e0bd3f78d91fa552479bb9c23ac09cbb1fd6",
    {}, "", 0, true, vadSources
};
constexpr ModelFile parakeetFiles[]{
    {"encoder.int8.onnx", "92a10bd9c23936ea0566c29f963bc57c2a5df4261b6a8921c39abea66557ca8b", 652282309},
    {"decoder.int8.onnx", "4d097bae3bac5c96018d5293ba39f1b657296102b142affda40378f38b020f41", 7257753},
    {"joiner.int8.onnx", "77a29f3e5ac7d37074e0af465391b80f314015d5b97f0f90c6c7767f1d56f428", 1739080},
    {"tokens.txt", "ec182b70dd42113aff6c5372c75cac58c952443eb22322f57bbd7f53977d497d", 9384},
};
constexpr ModelFile whisperFiles[]{
    {"turbo-encoder.int8.onnx", "b02dcdf54f348741e93fe732b67d933c8dcb6735655f710640143081db38878b", 674716297},
    {"turbo-decoder.int8.onnx", "20accd02388482eb3a46bd615631adfdc85e1eb2c7db9ea3f02a40ffe6b81547", 361080764},
    {"turbo-tokens.txt", "b34b360dbb493e781e479794586d661700670d65564001f23024971d1f2fa126", 816730},
};
constexpr ModelSource parakeetSources[]{
    {"https://gh-proxy.com/https://github.com/k2-fsa/sherpa-onnx/releases/download/asr-models/sherpa-onnx-nemo-parakeet-tdt-0.6b-v2-int8.tar.bz2"},
    {"https://huggingface.co/csukuangfj/sherpa-onnx-nemo-parakeet-tdt-0.6b-v2-int8/resolve/84b478d541cdbf0c296a7ab5f1e20a6f8f998114/", true},
    {"https://hf-mirror.com/csukuangfj/sherpa-onnx-nemo-parakeet-tdt-0.6b-v2-int8/resolve/84b478d541cdbf0c296a7ab5f1e20a6f8f998114/", true},
};
constexpr ModelSource whisperSources[]{
    {"https://gh-proxy.com/https://github.com/k2-fsa/sherpa-onnx/releases/download/asr-models/sherpa-onnx-whisper-turbo.tar.bz2"},
    {"https://huggingface.co/csukuangfj/sherpa-onnx-whisper-turbo/resolve/2ca6ff69fc878651b770880507669577ac41c2ff/", true},
    {"https://hf-mirror.com/csukuangfj/sherpa-onnx-whisper-turbo/resolve/2ca6ff69fc878651b770880507669577ac41c2ff/", true},
};
constexpr ModelAsset parakeet[]{
    runtime, vad,
    {"models/parakeet-tdt-0.6b-v2-int8",
     "https://github.com/k2-fsa/sherpa-onnx/releases/download/asr-models/sherpa-onnx-nemo-parakeet-tdt-0.6b-v2-int8.tar.bz2",
     482440461, "6fc4426b54aa549a0019b8a75b8dea59164e71790a37ac56a045ad57f915f714",
     parakeetFiles, "sherpa-onnx-nemo-parakeet-tdt-0.6b-v2-int8/", 1, false, parakeetSources}
};
constexpr ModelAsset whisper[]{
    runtime, vad,
    {"models/whisper-large-v3-turbo-int8",
     "https://github.com/k2-fsa/sherpa-onnx/releases/download/asr-models/sherpa-onnx-whisper-turbo.tar.bz2",
     563790207, "b11acbbcd660b44a8e0df33724feb5aaa709cf65668f2823d59f656312544f22",
     whisperFiles, "sherpa-onnx-whisper-turbo/", 1, false, whisperSources}
};
// Speaker embeddings for per-character voices: 3D-Speaker CAM++ trained on
// VoxCeleb (Apache-2.0), exported by sherpa-onnx. 16 kHz like recognition.
constexpr ModelSource speakerSources[]{
    {"https://gh-proxy.com/https://github.com/k2-fsa/sherpa-onnx/releases/download/speaker-recongition-models/3dspeaker_speech_campplus_sv_en_voxceleb_16k.onnx"},
};
constexpr ModelAsset speaker[]{{
    "speaker/3dspeaker_speech_campplus_sv_en_voxceleb_16k.onnx",
    "https://github.com/k2-fsa/sherpa-onnx/releases/download/speaker-recongition-models/3dspeaker_speech_campplus_sv_en_voxceleb_16k.onnx",
    29596979, "98daf9bcf1c8abf3db374fec4c27a5eda7c58705bb3f180d057b085a72a88bb5",
    {}, "", 0, true, speakerSources
}};
// sherpa-onnx 2.x dropped the espeak-ng text front end that Piper voices need,
// so the voice worker keeps the last 1.x runtime in its own folder (its own
// process too: --tts-worker). Recognition stays on runtimeVersion.
inline constexpr auto ttsRuntimeVersion = "1.13.8";
constexpr ModelFile ttsRuntimeFiles[]{
    {"sherpa-onnx-c-api.dll", "2557f6b3828176556d68f418de1448ff9f8a336dc5d01929ee6fa06c38380d67", 3586560},
    {"onnxruntime.dll", "9ab1e925c610b42410b1ebacc61306436282522221bf3b3c6ea5950d000d44be", 14203904},
    {"onnxruntime_providers_shared.dll", "3ef52275f70976fd0ac83f6a4e516cad045622851d5d4ce692f0926333cc8062", 10752},
};
constexpr ModelSource ttsRuntimeSources[]{
    {"https://gh-proxy.com/https://github.com/k2-fsa/sherpa-onnx/releases/download/v1.13.8/sherpa-onnx-v1.13.8-win-x64-shared-MD-MinSizeRel-lib.tar.bz2"},
};
constexpr ModelAsset ttsRuntime{
    "tts-runtime-1.13.8",
    "https://github.com/k2-fsa/sherpa-onnx/releases/download/v1.13.8/sherpa-onnx-v1.13.8-win-x64-shared-MD-MinSizeRel-lib.tar.bz2",
    6175461, "3d3afa1da26239d51e9efcd4831537897d8a6a50cefa980461bfa93e24b2b0a3",
    ttsRuntimeFiles, "sherpa-onnx-v1.13.8-win-x64-shared-MD-MinSizeRel-lib/lib/", 2, true, ttsRuntimeSources
};
// Piper "siwis" French voice (int8), packaged for sherpa-onnx. Only the files
// French needs are extracted: the model, its tokens, the model card (dataset
// licence) and the espeak-ng phoneme data for fr.
constexpr ModelFile piperFiles[]{
    {"fr_FR-siwis-medium.onnx", "ac51a90dca3b6e8e601524ba7d5a6f9827449ad2a81802b64bee6d834d3af83b", 18579718},
    {"tokens.txt", "87c8ef66eae5473ed0cc0366b3964c736ca6c5f676c979522ea31234e47430b9", 921},
    {"MODEL_CARD", "bd8b8d079d4d3d2c4cc20345889bbcd586d72f021a132f93357a763eb5232cce", 284},
    {"espeak-ng-data/phontab", "886f3fa402cb0ba73d483aa8ad000af47a6b7cc06293c75a97913fba68a530f6", 55796},
    {"espeak-ng-data/phondata", "4e0288957874029a8c3c9f41a8f517ad4bf18127046decbdd4b9d1d6807ce3a3", 550424},
    {"espeak-ng-data/phonindex", "3ca7b8fa3b42624e4b0f152707e7a39245fce569aa99ea47c055d9e622fcf0c4", 39074},
    {"espeak-ng-data/intonations", "3f8af65fd3eda9759a10f021d61361c120871f463515229c925995c7f90918cc", 2040},
    {"espeak-ng-data/fr_dict", "e399ab924c4d10beef1fc310b30ea56e4ddfd8b4b64b8ed978e9c65394d49b2d", 63727},
    {"espeak-ng-data/lang/roa/fr", "95f44834b48c075dad13eace54d2c98ff79b81aa0074dd67eebaf66c2909eef8", 79},
};
constexpr ModelSource piperSources[]{
    {"https://gh-proxy.com/https://github.com/k2-fsa/sherpa-onnx/releases/download/tts-models/vits-piper-fr_FR-siwis-medium-int8.tar.bz2"},
};
constexpr ModelAsset piper[]{
    ttsRuntime,
    {"voices/piper-fr_FR-siwis-medium-int8",
     "https://github.com/k2-fsa/sherpa-onnx/releases/download/tts-models/vits-piper-fr_FR-siwis-medium-int8.tar.bz2",
     20914888, "3909cff9b3cfd4820c66aa13bf554315c82e34899c161f0b446ece372bc4b5ec",
     piperFiles, "vits-piper-fr_FR-siwis-medium-int8/", 1, false, piperSources, true}
};
}

std::span<const ModelAsset> piperAssets() { return piper; }

namespace {
// Each archive also carries espeak-ng data; the base voice's copy is used.
constexpr ModelFile upmcFiles[]{
    {"fr_FR-upmc-medium.onnx", "24504fce585a390b7e5131ecab96cff44e8509ac0f8606877dc77adbfcea91d6", 21992217},
    {"tokens.txt", "ef3a7e4a8d1af0c9d4dc45aaae1a6242ebe24a7ed6f3d025a49eb29682784c6d", 940},
    {"MODEL_CARD", "cf1ac7309e0e04bb159b7e6ae80bc8f66bfce9bdfb3e62ae93a6f57e210ab98a", 316},
};
constexpr ModelFile gillesFiles[]{
    {"fr_FR-gilles-low.onnx", "3ec698a455f75f82de35e845b74bc9c30764af14713b4c19246909387ca9a268", 18555536},
    {"tokens.txt", "42d1a69ed2b91a51928a711aa228ed9f3dc021c6d359a3e9c4f37eb1d20f80bd", 763},
    {"MODEL_CARD", "29d0964475ce042f5cd59c46bbd996fac785a84476c09d0973295d3528456974", 300},
};
constexpr ModelFile tomFiles[]{
    {"fr_FR-tom-medium.onnx", "3ad5bd8fcd50fdebf79a642dd230ab1d1433c5daf471aa41f35e53f0489ecdd9", 18584289},
    {"tokens.txt", "ef3a7e4a8d1af0c9d4dc45aaae1a6242ebe24a7ed6f3d025a49eb29682784c6d", 940},
    {"MODEL_CARD", "ece4132df4a1ae2f90e22c9f01539aec14acb7f8dc8ded64edd2051945d0f1e9", 233},
};
constexpr ModelSource upmcSources[]{
    {"https://gh-proxy.com/https://github.com/k2-fsa/sherpa-onnx/releases/download/tts-models/vits-piper-fr_FR-upmc-medium-int8.tar.bz2"},
};
constexpr ModelSource gillesSources[]{
    {"https://gh-proxy.com/https://github.com/k2-fsa/sherpa-onnx/releases/download/tts-models/vits-piper-fr_FR-gilles-low-int8.tar.bz2"},
};
constexpr ModelSource tomSources[]{
    {"https://gh-proxy.com/https://github.com/k2-fsa/sherpa-onnx/releases/download/tts-models/vits-piper-fr_FR-tom-medium-int8.tar.bz2"},
};
// Second pack: Tjiho 1 and 2 (Tjiho's 3rd model is the same file as "tom").
// The MLS model (125 voices) was tried and left out: Whisper heard babble, not French.
constexpr ModelFile tjiho1Files[]{
    {"fr_FR-tjiho-model1.onnx", "c4c49fbeede5eb479c6dca8d1c529a7317decdd65b977e975c4c6845b03473af", 18584299},
    {"tokens.txt", "ef3a7e4a8d1af0c9d4dc45aaae1a6242ebe24a7ed6f3d025a49eb29682784c6d", 940},
    {"MODEL_CARD", "8eea2142e6f3bed0d7fd29e5a7e19eeccf1497218d3c5435b825dfb7f2dde9d3", 77},
    {"LICENSE.txt", "d24cf71f2b1428e54dae699e7a65540d3d69517e33ba2fd0213f501bd5474341", 33943},
};
constexpr ModelFile tjiho2Files[]{
    {"fr_FR-tjiho-model2.onnx", "78ecbbe24246903c088088a5b4b86b133c2b698137da2105a27cc5af4109b6a6", 18584295},
    {"tokens.txt", "ef3a7e4a8d1af0c9d4dc45aaae1a6242ebe24a7ed6f3d025a49eb29682784c6d", 940},
    {"MODEL_CARD", "8eea2142e6f3bed0d7fd29e5a7e19eeccf1497218d3c5435b825dfb7f2dde9d3", 77},
    {"LICENSE.txt", "d24cf71f2b1428e54dae699e7a65540d3d69517e33ba2fd0213f501bd5474341", 33943},
};
constexpr ModelSource tjiho1Sources[]{
    {"https://gh-proxy.com/https://github.com/k2-fsa/sherpa-onnx/releases/download/tts-models/vits-piper-fr_FR-tjiho-model1-int8.tar.bz2"},
};
constexpr ModelSource tjiho2Sources[]{
    {"https://gh-proxy.com/https://github.com/k2-fsa/sherpa-onnx/releases/download/tts-models/vits-piper-fr_FR-tjiho-model2-int8.tar.bz2"},
};
constexpr ModelAsset piperExtra[]{
    {"voices/piper-fr_FR-upmc-medium-int8",
     "https://github.com/k2-fsa/sherpa-onnx/releases/download/tts-models/vits-piper-fr_FR-upmc-medium-int8.tar.bz2",
     22588190, "ec4930dd3778e19e6ea2bc0d16c5a50a82f428ba7ee43dceab1df7efbaf9f1d3",
     upmcFiles, "vits-piper-fr_FR-upmc-medium-int8/", 1, false, upmcSources, true},
    {"voices/piper-fr_FR-gilles-low-int8",
     "https://github.com/k2-fsa/sherpa-onnx/releases/download/tts-models/vits-piper-fr_FR-gilles-low-int8.tar.bz2",
     21248965, "92d2bfd9b6b32b9787557c466b15620e453aecc10ec521762660e034941b3c43",
     gillesFiles, "vits-piper-fr_FR-gilles-low-int8/", 1, false, gillesSources, true},
    {"voices/piper-fr_FR-tom-medium-int8",
     "https://github.com/k2-fsa/sherpa-onnx/releases/download/tts-models/vits-piper-fr_FR-tom-medium-int8.tar.bz2",
     21019617, "b158f884eb4231b8dddd372c3dc506949630c992a8e48ca692a90323e8bb4e09",
     tomFiles, "vits-piper-fr_FR-tom-medium-int8/", 1, false, tomSources, true},
    {"voices/piper-fr_FR-tjiho-model1-int8",
     "https://github.com/k2-fsa/sherpa-onnx/releases/download/tts-models/vits-piper-fr_FR-tjiho-model1-int8.tar.bz2",
     21032428, "37b67c70f16495737eb053dad44ce3fb57e6cc1137de33c9ac72b5c4c7f82cb7",
     tjiho1Files, "vits-piper-fr_FR-tjiho-model1-int8/", 1, false, tjiho1Sources, true},
    {"voices/piper-fr_FR-tjiho-model2-int8",
     "https://github.com/k2-fsa/sherpa-onnx/releases/download/tts-models/vits-piper-fr_FR-tjiho-model2-int8.tar.bz2",
     21030373, "28b22750bffbcdcb69065bf1151dea552e449a1e729f7fd07ec02a0cc273f942",
     tjiho2Files, "vits-piper-fr_FR-tjiho-model2-int8/", 1, false, tjiho2Sources, true},
};
constexpr PiperVoiceInfo piperVoiceList[]{
    {"siwis", "Siwis", 2, -1, 0, "CC BY 4.0"},
    {"upmc:0", "Jessica", 2, 0, 0, "CC BY-SA 4.0"},
    {"upmc:1", "Pierre", 1, 0, 1, "CC BY-SA 4.0"},
    {"gilles", "Gilles", 1, 1, 0, "CC0"},
    {"tom", "Tom", 1, 2, 0, "AGPL-3.0"},
    {"tjiho:1", "Tjiho 1", 1, 3, 0, "AGPL-3.0"},
    {"tjiho:2", "Tjiho 2", 1, 4, 0, "AGPL-3.0"},
};
}

std::span<const ModelAsset> piperVoiceAssets() { return piperExtra; }
std::span<const ModelAsset> piperVoicePack(size_t pack) {
    const std::span<const ModelAsset> all(piperExtra);
    return pack == 0 ? all.subspan(0, 3) : all.subspan(3);
}
std::span<const PiperVoiceInfo> piperVoices() { return piperVoiceList; }
const PiperVoiceInfo* piperVoice(std::string_view id) {
    for (const auto& v : piperVoiceList)
        if (id == v.id) return &v;
    return nullptr;
}
const ModelAsset& speakerAsset() { return speaker[0]; }
std::span<const ModelAsset> speakerAssets() { return speaker; }
const char* piperRuntimeVersion() { return ttsRuntimeVersion; }

QString root(const QString& dataDirectory) {
    return QDir(dataDirectory).absoluteFilePath(QStringLiteral("live-asr"));
}

std::span<const ModelAsset> assets(int model) {
    switch (model) {
    case Parakeet: return parakeet;
    case Whisper: return whisper;
    default: return {};
    }
}

const ModelAsset* installedRuntime(const QString& folder, bool contents) {
    if (ModelAssets::verify(folder, runtime, contents)) return &runtime;
    if (ModelAssets::verify(folder, legacyRuntime, contents)) return &legacyRuntime;
    return nullptr;
}

bool verify(const QString& folder, int model, bool contents) {
    const auto bundle = assets(model);
    return !bundle.empty() && installedRuntime(folder, contents) &&
        std::ranges::all_of(bundle.subspan(1), [&](const ModelAsset& asset) {
            return ModelAssets::verify(folder, asset, contents);
        });
}

QString whisperLanguage(const QString& language) {
    return language.section(QLatin1Char('-'), 0, 0).toLower();
}
}
