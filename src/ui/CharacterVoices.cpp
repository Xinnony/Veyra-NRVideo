// SPDX-License-Identifier: GPL-3.0-only
#include "CharacterVoices.h"
#include "ElevenLabsVoice.h"
#include "SpeakerGender.h"
#include "SpeechVoice.h"
#include "veyra/Log.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmreg.h>

#include <QDateTime>
#include <QDir>
#include <QHttpMultiPart>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSaveFile>
#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>
#include <format>
#include <functional>
#include <map>
#include <mutex>
#include <numeric>

namespace veyra::ui {
namespace {
constexpr size_t maxLines = 24;
constexpr int maxVoices = 24;
// Past this many samples a voice's fingerprint moves slowly (new lines weigh 1/n).
constexpr int sampleWeightCap = 30;
// A clip this long is worth keeping over a longer but older one.
constexpr size_t goodClipSamples = size_t(asr::sampleRate) * 6 / 5;
// Voice cloning: clips kept per character (newest first out past the cap), and
// what an automatic clone needs before it starts.
constexpr int maxCloneSecondsValue = 300;
constexpr size_t maxCloneSamples = size_t(asr::sampleRate) * maxCloneSecondsValue;
constexpr size_t maxCloneClips = 300;
// Every character's clips on disk together (about 54 minutes at 16 kHz mono):
// past it the oldest go first.
constexpr qint64 maxCloneDiskBytes = 100ll * 1024 * 1024;
constexpr int manualCloneSeconds = 10;
// Names of the voices Veyra clones on the account ("Veyra · Jason").
const QString clonePrefix = QStringLiteral("Veyra \u00b7 ");
// A line's fingerprint is looked up by its end time; recognition and
// translation stamps of one line agree within this slack.
constexpr qint64 lineSlackUs = 400000;

void normalize(std::vector<float>& v) {
    const double norm = std::sqrt(std::inner_product(v.begin(), v.end(), v.begin(), 0.0));
    if (norm <= 1e-9) return;
    for (auto& x : v) x = float(x / norm);
}

float cosine(const std::vector<float>& a, const std::vector<float>& b) {
    if (a.size() != b.size() || a.empty()) return -1.0f;
    return float(std::inner_product(a.begin(), a.end(), b.begin(), 0.0));
}

// Weighted mean of two unit fingerprints, back on the unit sphere.
void blend(std::vector<float>& into, int intoWeight, const std::vector<float>& from, int fromWeight) {
    if (into.size() != from.size() || intoWeight + fromWeight <= 0) return;
    for (size_t i = 0; i < into.size(); ++i)
        into[i] = (into[i] * float(intoWeight) + from[i] * float(fromWeight)) / float(intoWeight + fromWeight);
    normalize(into);
}

QString cleanName(QString name) { return name.simplified().left(40); }

// "JASON", "Jason" and an OCR'd "Jason." are one character.
QString nameKey(const QString& name) {
    QString key;
    for (const QChar c : name)
        if (c.isLetterOrNumber()) key += c.toLower();
    return key;
}

// The language an ElevenLabs accent label belongs to ("american" -> en, "parisian" -> fr).
QString languageOfAccent(const QString& accent) {
    static const std::pair<const char*, const char*> table[] = {
        {"american", "en"}, {"british", "en"}, {"english", "en"}, {"australian", "en"}, {"irish", "en"},
        {"scottish", "en"}, {"canadian", "en"}, {"new zealand", "en"}, {"south african", "en"},
        {"french", "fr"}, {"parisian", "fr"}, {"quebec", "fr"}, {"belgian", "fr"}, {"swiss french", "fr"},
        {"german", "de"}, {"austrian", "de"}, {"spanish", "es"}, {"castilian", "es"}, {"mexican", "es"},
        {"latin american", "es"}, {"argentin", "es"}, {"colombian", "es"}, {"italian", "it"}, {"portuguese", "pt"},
        {"brazilian", "pt"}, {"japanese", "ja"}, {"chinese", "zh"}, {"mandarin", "zh"}, {"cantonese", "zh"},
        {"korean", "ko"}, {"russian", "ru"}, {"arabic", "ar"}, {"dutch", "nl"}, {"polish", "pl"}, {"swedish", "sv"},
        {"turkish", "tr"}, {"hindi", "hi"}, {"thai", "th"}, {"vietnamese", "vi"}};
    const auto a = accent.toLower().trimmed();
    if (a == u"us" || a == u"uk") return QStringLiteral("en");
    for (const auto& [name, code] : table)
        if (a.contains(QLatin1String(name))) return QString::fromLatin1(code);
    return {};
}

// The region an ElevenLabs accent label stands for, as a locale ("british" -> en-GB).
QString localeOfAccent(const QString& accent) {
    static const std::pair<const char*, const char*> table[] = {
        {"american", "en-US"}, {"british", "en-GB"}, {"australian", "en-AU"}, {"irish", "en-IE"},
        {"scottish", "en-GB"}, {"canadian", "en-CA"}, {"new zealand", "en-NZ"}, {"south african", "en-ZA"},
        {"indian", "en-IN"}, {"parisian", "fr-FR"}, {"quebec", "fr-CA"}, {"belgian", "fr-BE"}, {"swiss", "fr-CH"},
        {"french", "fr-FR"}, {"austrian", "de-AT"}, {"german", "de-DE"}, {"mexican", "es-MX"}, {"argentin", "es-AR"},
        {"colombian", "es-CO"}, {"castilian", "es-ES"}, {"spanish", "es-ES"}, {"brazilian", "pt-BR"},
        {"portuguese", "pt-PT"}, {"italian", "it-IT"}, {"japanese", "ja-JP"}, {"korean", "ko-KR"}};
    const auto a = accent.toLower().trimmed();
    if (a == u"us") return QStringLiteral("en-US");
    if (a == u"uk") return QStringLiteral("en-GB");
    for (const auto& [name, locale] : table)
        if (a.contains(QLatin1String(name))) return QString::fromLatin1(locale);
    return {};
}

bool isDash(QChar c) { return c == u'-' || c == QChar(0x2013) || c == QChar(0x2014); }

// A word ending in a dot that does not end a sentence: an initial ("J.", "J.D.")
// or a title ("M.", "Mme.", "Dr.", "Sgt.").
bool isAbbreviation(const QString& word) {
    static const QStringList titles{QStringLiteral("mme"), QStringLiteral("mlle"), QStringLiteral("mrs"),
        QStringLiteral("sgt"), QStringLiteral("cpt"), QStringLiteral("col"), QStringLiteral("gen"),
        QStringLiteral("ste"), QStringLiteral("prof"), QStringLiteral("mgr"), QStringLiteral("cdt"),
        QStringLiteral("lieut"), QStringLiteral("capt")};
    const auto key = nameKey(word);
    return key.size() <= 2 || titles.contains(key);
}
}

// The player's synth: "synthesizes" the clip the user asked to hear.
struct CharacterVoices::ClipSlot {
    std::mutex mutex;
    std::vector<int16_t> pcm;
};

namespace {
class ClipSynth final : public SpeechSynth {
public:
    using Source = std::function<std::vector<int16_t>()>;
    explicit ClipSynth(Source source) : source_(std::move(source)) {}
    bool setLanguage(const std::wstring&) override { return true; }
    std::optional<SpeechAudio> synthesize(const std::wstring&, double) override;

private:
    Source source_;
};
}

// --- list model -------------------------------------------------------------

int VoiceListModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : int(owner_.voices_.size());
}

QVariant VoiceListModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || size_t(index.row()) >= owner_.voices_.size()) return {};
    const auto& v = owner_.voices_[size_t(index.row())];
    switch (role) {
    case Qt::DisplayRole:
    case Label: return owner_.label(v);
    case Name: return v.name;
    case Named: return !v.name.isEmpty();
    case Samples: return v.samples;
    case WindowsVoice: return v.windowsVoice;
    case ElevenVoice: return v.elevenVoice;
    case HasClip: return !v.clip.empty();
    case Seconds: return double(v.clip.size()) / double(asr::sampleRate);
    case Current: return v.id == owner_.currentId_;
    case Playing: return v.id == owner_.playingId_;
    case LastLine: return v.lastLine;
    case Gender: return owner_.genderOf(v);
    case GenderSet: return v.genderSet;
    case Pitch: return v.pitch;
    case Rate: return v.rate;
    case Stability: return v.stability;
    case Style: return v.style;
    case PiperVoice: return v.piperVoice;
    case CloneState: return owner_.cloneStateOf(v);
    case CloneClips: return int(v.cloneClips.size());
    case CloneSeconds: return double(v.cloneSamples) / double(asr::sampleRate);
    case Gain: return v.gain;
    case RemixedVoice: return v.remixedVoice;
    default: return {};
    }
}

QHash<int, QByteArray> VoiceListModel::roleNames() const {
    return {{Label, "label"}, {Name, "name"}, {Named, "named"}, {Samples, "samples"},
            {WindowsVoice, "windowsVoice"}, {ElevenVoice, "elevenVoice"}, {HasClip, "hasClip"},
            {Seconds, "seconds"}, {Current, "current"}, {Playing, "playing"}, {LastLine, "lastLine"},
            {Gender, "gender"}, {GenderSet, "genderSet"}, {Pitch, "pitch"}, {Rate, "rate"},
            {Stability, "stability"}, {Style, "style"}, {PiperVoice, "piperVoice"},
            {CloneState, "cloneState"}, {CloneClips, "cloneClips"}, {CloneSeconds, "cloneSeconds"}, {Gain, "gain"},
            {RemixedVoice, "remixedVoice"}};
}

// --- voices -----------------------------------------------------------------

CharacterVoices::CharacterVoices(const QString& dataDirectory, QObject* parent)
    : QObject(parent), file_(QDir(dataDirectory).filePath(QStringLiteral("live-characters.json"))),
      cloneAudio_(QDir(dataDirectory).filePath(QStringLiteral("live-clone-audio")), maxCloneDiskBytes),
      assets_(asr::root(dataDirectory), asr::speakerAssets()), clipSlot_(std::make_shared<ClipSlot>()) {
    connect(&assets_, &ModelAssets::changed, this, &CharacterVoices::changed);
    previewGuard_.setSingleShot(true);
    previewGuard_.setInterval(30000);
    connect(&previewGuard_, &QTimer::timeout, this, &CharacterVoices::endPreview);
    // Rows move when a character is removed: the previewed row is read again.
    connect(this, &CharacterVoices::voicesChanged, this, &CharacterVoices::previewChanged);
    load();
    elevenSent_ = std::make_shared<elevenlabs::Usage>();
    usageClock_.start();
    usageTick_.setInterval(1000);
    connect(&usageTick_, &QTimer::timeout, this, &CharacterVoices::usageTick);
    elevenKey_ = elevenlabs::loadKey();
    if (!elevenKey_.empty()) {
        refreshElevenVoices();
        refreshElevenUsage();
        usageTick_.start();
    }
    player_ = std::make_unique<SpeechVoice>(
        [slot = clipSlot_] {
            return std::make_unique<ClipSynth>([slot] {
                std::lock_guard lock(slot->mutex);
                return slot->pcm;
            });
        },
        // Voice thread: hop to the UI thread. The player is destroyed (and its
        // thread joined) before this object, so the queued call finds it alive
        // or is discarded with it.
        [this](bool speaking) {
            QMetaObject::invokeMethod(this, [this, speaking] {
                setPlaying(speaking ? pendingPlayId_ : -1);
                if (!speaking && remixPlaying_ >= 0) {
                    remixPlaying_ = -1;
                    emit remixChanged();
                }
            }, Qt::QueuedConnection);
        });
}

CharacterVoices::~CharacterVoices() = default;

std::optional<SpeechAudio> ClipSynth::synthesize(const std::wstring&, double) {
    const auto pcm = source_();
    if (pcm.empty()) return std::nullopt;
    SpeechAudio audio;
    audio.pcm.resize(pcm.size() * sizeof(int16_t));
    std::memcpy(audio.pcm.data(), pcm.data(), audio.pcm.size());
    WAVEFORMATEX format{};
    format.wFormatTag = WAVE_FORMAT_PCM;
    format.nChannels = 1;
    format.nSamplesPerSec = asr::sampleRate;
    format.wBitsPerSample = 16;
    format.nBlockAlign = 2;
    format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;
    audio.format.resize(sizeof(format));
    std::memcpy(audio.format.data(), &format, sizeof(format));
    return audio;
}

void CharacterVoices::load() {
    QFile file(file_);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 4 * 1024 * 1024) return;
    const auto root = QJsonDocument::fromJson(file.readAll()).object();
    enabled_ = root.value(QStringLiteral("enabled")).toBool();
    threshold_ = std::clamp(root.value(QStringLiteral("threshold")).toInt(50), 20, 90);
    elevenDefault_ = root.value(QStringLiteral("elevenDefault")).toString().left(64);
    autoVoices_ = root.value(QStringLiteral("autoVoices")).toBool(true);
    autoClone_ = root.value(QStringLiteral("autoClone")).toBool(false);
    cloneAfter_ = std::clamp(root.value(QStringLiteral("cloneAfter")).toInt(20), 5, 200);
    cloneSeconds_ = std::clamp(root.value(QStringLiteral("cloneSeconds")).toInt(120), 30, maxCloneSecondsValue);
    for (const auto& entry : root.value(QStringLiteral("characters")).toArray()) {
        const auto object = entry.toObject();
        Voice v;
        v.id = nextId_++;
        v.name = cleanName(object.value(QStringLiteral("name")).toString());
        v.samples = std::max(1, object.value(QStringLiteral("samples")).toInt(1));
        v.windowsVoice = object.value(QStringLiteral("windowsVoice")).toString().left(512);
        v.elevenVoice = object.value(QStringLiteral("elevenVoice")).toString().left(64);
        v.piperVoice = object.value(QStringLiteral("piperVoice")).toString().left(32);
        v.clonedVoice = object.value(QStringLiteral("clonedVoice")).toString().left(64);
        v.remixedVoice = object.value(QStringLiteral("remixedVoice")).toString().left(64);
        v.reclone = !v.clonedVoice.isEmpty() && object.value(QStringLiteral("reclone")).toBool();
        for (const auto& value : object.value(QStringLiteral("embedding")).toArray()) v.embedding.push_back(float(value.toDouble()));
        normalize(v.embedding);
        // A key with tuning ("id#pitch=0.85", from the first automatic voices) becomes id + tuning.
        VoiceTune tune;
        v.windowsVoice = QString::fromStdWString(parseVoiceKey(v.windowsVoice.toStdWString(), tune));
        v.pitch = std::clamp(object.value(QStringLiteral("pitch")).toDouble(tune.pitch), 0.5, 1.5);
        v.rate = std::clamp(object.value(QStringLiteral("rate")).toDouble(1.0), 0.5, 2.0);
        v.stability = std::clamp(object.value(QStringLiteral("stability")).toDouble(-1.0), -1.0, 1.0);
        v.style = std::clamp(object.value(QStringLiteral("style")).toDouble(-1.0), -1.0, 1.0);
        v.gain = std::clamp(object.value(QStringLiteral("gain")).toDouble(1.0), 0.0, 5.0);
        v.genderSet = std::clamp(object.value(QStringLiteral("gender")).toInt(0), 0, 2);
        v.male = std::clamp(object.value(QStringLiteral("male")).toDouble(0), 0.0, 1000.0);
        v.female = std::clamp(object.value(QStringLiteral("female")).toDouble(0), 0.0, 1000.0);
        // Files from before automatic voices: a character with a voice chose it.
        v.autoVoice = object.contains(QStringLiteral("autoVoice")) ? object.value(QStringLiteral("autoVoice")).toBool()
                                                                    : v.windowsVoice.isEmpty() && v.elevenVoice.isEmpty();
        v.assignedFor = genderOf(v);
        // A voice known only from subtitles has a name and no fingerprint.
        if (!v.name.isEmpty() && voices_.size() < size_t(maxVoices))
            voices_.push_back(std::move(v));
    }
    // The clips gathered before Veyra closed. A cloned character records no
    // more (unless a new clone was asked for): anything left of it goes.
    for (auto& v : voices_) {
        if (!v.clonedVoice.isEmpty() && !v.reclone) {
            cloneAudio_.clear(v.name);
            continue;
        }
        for (auto& clip : cloneAudio_.load(v.name)) {
            v.cloneSamples += clip.pcm.size();
            v.cloneClips.push_back({std::move(clip.pcm), clip.file});
        }
        trimCloneClips(v);
    }
}

// Only named voices are kept between runs; detected ones are per session.
void CharacterVoices::save() const {
    QJsonArray list;
    for (const auto& v : voices_) {
        if (v.name.isEmpty()) continue;
        QJsonArray embedding;
        for (const float x : v.embedding) embedding.append(std::round(double(x) * 100000.0) / 100000.0);
        list.append(QJsonObject{{"name", v.name}, {"samples", v.samples}, {"windowsVoice", v.windowsVoice},
                                {"elevenVoice", v.elevenVoice}, {"embedding", embedding}, {"gender", v.genderSet},
                                {"male", std::round(v.male * 100.0) / 100.0}, {"female", std::round(v.female * 100.0) / 100.0},
                                {"autoVoice", v.autoVoice}, {"pitch", v.pitch}, {"rate", v.rate},
                                {"stability", v.stability}, {"style", v.style}, {"gain", v.gain}, {"piperVoice", v.piperVoice},
                                {"clonedVoice", v.clonedVoice}, {"remixedVoice", v.remixedVoice}, {"reclone", v.reclone}});
    }
    QSaveFile file(file_);
    if (!file.open(QIODevice::WriteOnly)) return;
    file.write(QJsonDocument(QJsonObject{{"enabled", enabled_}, {"threshold", threshold_},
        {"elevenDefault", elevenDefault_}, {"autoVoices", autoVoices_}, {"autoClone", autoClone_},
        {"cloneAfter", cloneAfter_}, {"cloneSeconds", cloneSeconds_}, {"characters", list}}).toJson(QJsonDocument::Indented));
    file.commit();
}

QString CharacterVoices::label(const Voice& voice) const {
    return voice.name.isEmpty() ? tr("声音 %1").arg(voice.number) : voice.name;
}

int CharacterVoices::rowOf(int id) const {
    for (size_t i = 0; i < voices_.size(); ++i)
        if (voices_[i].id == id) return int(i);
    return -1;
}

int CharacterVoices::unnamedCount() const {
    return int(std::ranges::count_if(voices_, [](const Voice& v) { return v.name.isEmpty(); }));
}

void CharacterVoices::refreshRow(int row) {
    if (row < 0 || size_t(row) >= voices_.size()) return;
    const auto index = model_.index(row);
    emit model_.dataChanged(index, index);
}

void CharacterVoices::eraseRow(int row) {
    if (row < 0 || size_t(row) >= voices_.size()) return;
    const int id = voices_[size_t(row)].id;
    if (id == playingId_ || id == pendingPlayId_) {
        player_->cancel();
        pendingPlayId_ = -1;
        playingId_ = -1;
    }
    if (id == currentId_) currentId_ = -1;
    for (auto& line : lines_)
        if (line.voice == id) line.voice = -1;
    model_.beginRemoveRows({}, row, row);
    voices_.erase(voices_.begin() + row);
    model_.endRemoveRows();
}

void CharacterVoices::setEnabled(bool value) {
    if (enabled_ == value) return;
    enabled_ = value;
    if (!value) clearLines();
    else assignAll();
    save();
    emit changed();
}

void CharacterVoices::setThreshold(int value) {
    value = std::clamp(value, 20, 90);
    if (threshold_ == value) return;
    threshold_ = value;
    save();
    emit changed();
}

void CharacterVoices::addLine(qint64 beginUs, qint64 endUs, std::vector<float> embedding, const std::vector<float>& clip) {
    if (!enabled_ || embedding.empty()) return;
    normalize(embedding);
    int best = -1;
    float bestScore = -1.0f;
    for (size_t i = 0; i < voices_.size(); ++i) {
        const float s = cosine(voices_[i].embedding, embedding);
        if (s > bestScore) { bestScore = s; best = int(i); }
    }
    lastScore_ = std::max(bestScore, 0.0f);
    lastNew_ = false;
    int row = bestScore * 100.0f >= float(threshold_) ? best : -1;
    if (row >= 0) {
        auto& v = voices_[size_t(row)];
        blend(v.embedding, std::min(v.samples, sampleWeightCap), embedding, 1);
        ++v.samples;
        if (!v.name.isEmpty()) save();
    } else {
        // A new voice. When the list is full, the unnamed voice heard least
        // recently makes room; named voices are never dropped automatically.
        if (voices_.size() >= size_t(maxVoices)) {
            int oldest = -1;
            for (size_t i = 0; i < voices_.size(); ++i)
                if (voices_[i].name.isEmpty() && (oldest < 0 || voices_[i].lastHeard < voices_[size_t(oldest)].lastHeard))
                    oldest = int(i);
            eraseRow(oldest);
        }
        if (voices_.size() < size_t(maxVoices)) {
            Voice v;
            v.id = nextId_++;
            v.number = nextNumber_++;
            v.embedding = std::move(embedding);
            v.samples = 1;
            row = int(voices_.size());
            model_.beginInsertRows({}, row, row);
            voices_.push_back(std::move(v));
            model_.endInsertRows();
            lastNew_ = true;
            emit voicesChanged();
        }
    }
    const int previousRow = rowOf(currentId_);
    currentId_ = -1;
    if (row >= 0) {
        auto& v = voices_[size_t(row)];
        v.lastHeard = ++heardCounter_;
        // The newest clip that is long enough to recognize someone by.
        if (!clip.empty() && (clip.size() >= goodClipSamples || clip.size() > v.clip.size())) {
            v.clip.resize(clip.size());
            for (size_t i = 0; i < clip.size(); ++i)
                v.clip[i] = int16_t(std::lround(std::clamp(clip[i], -1.0f, 1.0f) * 32767.0f));
        }
        keepCloneClip(v, clip);
        // The pitch of the line hints at a man's or a woman's voice.
        const auto pitch = gender::ofPitch(gender::pitchHz(clip.data(), clip.size(), asr::sampleRate));
        v.male += pitch.male;
        v.female += pitch.female;
        if (assignVoices(v) && !v.name.isEmpty()) save();
        maybeClone(v);
        currentId_ = v.id;
        lastSpeaker_ = label(v);
    } else {
        lastSpeaker_.clear();
    }
    lines_.push_back({beginUs, endUs, currentId_});
    while (lines_.size() > maxLines) lines_.pop_front();
    refreshRow(previousRow);
    refreshRow(row);
    emit speakerChanged();
}

void CharacterVoices::clearLines() {
    lines_.clear();
    lastSpeaker_.clear();
    lastScore_ = 0.0;
    lastNew_ = false;
    const int previous = rowOf(currentId_);
    currentId_ = -1;
    refreshRow(previous);
    emit speakerChanged();
}

const CharacterVoices::Voice* CharacterVoices::voiceOfLine(qint64 endUs) const {
    if (!enabled_ || lines_.empty()) return nullptr;
    const Line* line = &lines_.back();
    if (endUs >= 0) {
        for (auto it = lines_.rbegin(); it != lines_.rend(); ++it)
            if (endUs >= it->beginUs - lineSlackUs && endUs <= it->endUs + lineSlackUs) { line = &*it; break; }
        // Otherwise the fingerprint of an early-committed line has not arrived
        // yet: the latest speaker is the best guess.
    }
    const int row = rowOf(line->voice);
    return row >= 0 ? &voices_[size_t(row)] : nullptr;
}

const CharacterVoices::Voice* CharacterVoices::voiceNamed(const QString& name) const {
    const auto key = nameKey(name);
    if (!enabled_ || key.isEmpty()) return nullptr;
    const auto it = std::ranges::find_if(voices_, [&](const Voice& v) { return nameKey(v.name) == key; });
    return it == voices_.end() ? nullptr : &*it;
}

QString CharacterVoices::windowsVoiceNamed(const QString& name) const {
    const auto* v = voiceNamed(name);
    return v ? windowsKey(*v) : QString{};
}

QString CharacterVoices::elevenVoiceNamed(const QString& name) const {
    const auto* v = voiceNamed(name);
    return v ? elevenKey(*v) : QString{};
}

QString CharacterVoices::piperVoiceNamed(const QString& name) const {
    const auto* v = voiceNamed(name);
    return v ? piperKey(*v) : QString{};
}

QString CharacterVoices::piperKey(const Voice& v) const {
    return QString::fromStdWString(voiceKey(v.piperVoice.toStdWString(), {v.pitch, v.rate, -1.0, -1.0, v.gain}));
}

QString CharacterVoices::windowsKey(const Voice& v) const {
    return QString::fromStdWString(voiceKey(v.windowsVoice.toStdWString(), {v.pitch, v.rate, -1.0, -1.0, v.gain}));
}

QString CharacterVoices::elevenKey(const Voice& v) const {
    return QString::fromStdWString(voiceKey(v.elevenVoice.toStdWString(), {1.0, v.rate, v.stability, v.style, v.gain}));
}

std::vector<CharacterVoices::SpokenPart> CharacterVoices::splitSpeakers(const QString& subtitle,
                                                                        const std::function<bool(const QString&)>& known) {
    // A name is one to three capitalised words right before a colon ("Jason:",
    // "LUCIA :", "Officer Brown:"). It counts at the start of the line or after
    // the end of a sentence, so "Note: 12:30" in the middle of a line is text.
    // The colon may end the text: OCR can catch the name before the line.
    static const QRegularExpression tag(QStringLiteral(
        R"((\p{Lu}[\p{L}\p{M}'\x{2019}.\-]*(?:\s\p{Lu}[\p{L}\p{M}'\x{2019}.\-]*){0,2})\s?[:;\x{FF1A}](?:\s+|$))"));
    static const QString sentenceEnd = QStringLiteral(".!?\"") + QChar(0x2026) + QChar(0x201D) + QChar(0x00BB);
    const auto text = subtitle.simplified();
    struct Tag { qsizetype start, end; QString name; };
    std::vector<Tag> tags;
    for (auto it = tag.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        // Names may hold a dot ("M. Dupont"), so the end of a sentence can be
        // caught with the name after it ("Non. Lucia:"): the name starts after
        // the last word ending a sentence that is not an abbreviation.
        auto words = m.captured(1).split(u' ', Qt::SkipEmptyParts);
        qsizetype skip = 0, skipChars = 0;
        for (qsizetype i = 0; i + 1 < words.size(); ++i)
            if (words[i].endsWith(u'.') && !isAbbreviation(words[i])) skip = i + 1;
        for (qsizetype i = 0; i < skip; ++i) skipChars += words[i].size() + 1;
        words = words.mid(skip);
        const qsizetype nameStart = m.capturedStart(1) + skipChars;
        const auto captured = words.join(u' ');
        const auto before = text.left(nameStart).trimmed();
        const bool lineStart = std::ranges::all_of(before, isDash);
        const bool afterSentence = !before.isEmpty() && sentenceEnd.contains(before.back());
        if (lineStart || afterSentence) {
            tags.push_back({nameStart, m.capturedEnd(), cleanName(captured)});
            continue;
        }
        // In the middle: two subtitles read as one ("Jason: Bouge Lucia: Viens"),
        // the first without its final mark. The name is the end of the capitalised
        // words ("Bouge Lucia" -> "Lucia"): a known character's, or one in
        // capitals before a capitalised word ("LUCIA: Viens").
        const auto after = text.mid(m.capturedEnd()).trimmed();
        const bool capitalAfter = !after.isEmpty() && after.front().isUpper();
        for (qsizetype n = words.size(); n >= 1; --n) {
            const auto name = words.mid(words.size() - n).join(u' ');
            const bool capitals = name == name.toUpper() && nameKey(name).size() >= 2 && capitalAfter;
            if (!(known && known(name)) && !capitals) continue;
            tags.push_back({nameStart + captured.size() - name.size(), m.capturedEnd(), cleanName(name)});
            break;
        }
    }
    std::vector<SpokenPart> parts;
    auto add = [&](QString speaker, qsizetype tagFrom, qsizetype from, qsizetype to) {
        while (from < to && (text[from].isSpace() || isDash(text[from]))) ++from;
        while (to > from && text[to - 1].isSpace()) --to;
        auto line = text.mid(from, to - from);
        // Punctuation left over from a cut ("!" before the next name) is not a line.
        if (std::ranges::none_of(line, [](QChar c) { return c.isLetterOrNumber(); })) return;
        if (!parts.empty() && parts.back().speaker == speaker) {
            parts.back().text += u' ' + line;
            parts.back().to = to;
        } else {
            parts.push_back({std::move(speaker), std::move(line), tagFrom, to, from});
        }
    };
    add({}, 0, 0, tags.empty() ? text.size() : tags.front().start);
    for (size_t i = 0; i < tags.size(); ++i)
        add(tags[i].name, tags[i].start, tags[i].end, i + 1 < tags.size() ? tags[i + 1].start : text.size());
    return parts;
}

std::vector<CharacterVoices::SpokenPart> CharacterVoices::splitKnownSpeakers(const QString& subtitle) const {
    auto parts = splitSpeakers(subtitle, [this](const QString& name) { return voiceNamed(name) != nullptr; });
    if (parts.empty() || !parts.front().speaker.isEmpty() || !enabled_) return parts;
    // "JASON Bouge !", "Jason. Bouge !" or "Jason Bouge !": a known name, written
    // in capitals, followed by a mark or by a capitalised word, at the very
    // start. "Jason est parti" stays text.
    auto& first = parts.front();
    const auto words = first.text.split(u' ', Qt::SkipEmptyParts);
    for (qsizetype n = std::min<qsizetype>(3, words.size() - 1); n >= 1; --n) {
        const auto candidate = words.mid(0, n).join(u' ');
        const auto* v = voiceNamed(candidate);
        if (!v) continue;
        static const QString marks = QStringLiteral(":;.,-|>") + QChar(0x2013) + QChar(0x2014) + QChar(0xFF1A);
        const bool capitals = candidate == candidate.toUpper() && nameKey(candidate).size() >= 2;
        const QChar last = candidate.back();
        const QChar next = words[n].front();
        if (!capitals && !marks.contains(last) && !marks.contains(next) && !next.isUpper()) continue;
        qsizetype at = first.textFrom + candidate.size();
        const auto simple = subtitle.simplified();
        while (at < first.to && (simple[at].isSpace() || marks.contains(simple[at]))) ++at;
        const auto rest = simple.mid(at, first.to - at).trimmed();
        if (std::ranges::none_of(rest, [](QChar c) { return c.isLetterOrNumber(); })) continue;
        first.speaker = v->name;
        first.text = rest;
        first.textFrom = at;
        break;
    }
    return parts;
}

void CharacterVoices::heardName(const QString& name, const QString& line, const QString& newText) {
    const auto clean = cleanName(name);
    const auto key = nameKey(clean);
    if (!enabled_ || key.isEmpty()) return;
    int row = -1;
    for (size_t i = 0; i < voices_.size(); ++i)
        if (nameKey(voices_[i].name) == key) { row = int(i); break; }
    lastNew_ = row < 0;
    if (row < 0) {
        // As for heard voices: a full list drops the unnamed voice heard least recently.
        if (voices_.size() >= size_t(maxVoices)) {
            int oldest = -1;
            for (size_t i = 0; i < voices_.size(); ++i)
                if (voices_[i].name.isEmpty() && (oldest < 0 || voices_[i].lastHeard < voices_[size_t(oldest)].lastHeard))
                    oldest = int(i);
            eraseRow(oldest);
        }
        if (voices_.size() >= size_t(maxVoices)) return;
        Voice v;
        v.id = nextId_++;
        v.name = clean;
        row = int(voices_.size());
        model_.beginInsertRows({}, row, row);
        voices_.push_back(std::move(v));
        model_.endInsertRows();
        emit voicesChanged();
    }
    auto& v = voices_[size_t(row)];
    ++v.samples;
    v.lastHeard = ++heardCounter_;
    v.lastLine = line.left(300);
    // What the character says about themself ("je suis prête") hints at their gender.
    const auto said = gender::ofLine(newText.isEmpty() ? line : newText);
    v.male += said.male;
    v.female += said.female;
    assignVoices(v);
    const int previousRow = rowOf(currentId_);
    currentId_ = v.id;
    lastSpeaker_ = label(v);
    lastScore_ = 1.0;
    lines_.push_back({0, 0, v.id});
    while (lines_.size() > maxLines) lines_.pop_front();
    save();
    refreshRow(previousRow);
    refreshRow(row);
    emit speakerChanged();
}

QString CharacterVoices::piperVoiceFor(qint64 endUs) const {
    const auto* v = voiceOfLine(endUs);
    return v ? piperKey(*v) : QString{};
}

QString CharacterVoices::windowsVoiceFor(qint64 endUs) const {
    const auto* v = voiceOfLine(endUs);
    return v ? windowsKey(*v) : QString{};
}

QString CharacterVoices::elevenVoiceFor(qint64 endUs) const {
    const auto* v = voiceOfLine(endUs);
    return v ? elevenKey(*v) : QString{};
}

void CharacterVoices::renameVoice(int row, const QString& name) {
    if (row < 0 || size_t(row) >= voices_.size()) return;
    const auto clean = cleanName(name);
    if (voices_[size_t(row)].name == clean) return;
    const auto other = std::ranges::find_if(voices_, [&](const Voice& v) {
        return !clean.isEmpty() && v.name.compare(clean, Qt::CaseInsensitive) == 0;
    });
    if (other != voices_.end() && other - voices_.begin() != row) {
        // Same name as another voice: one character, two fingerprints. Merge.
        auto& from = voices_[size_t(row)];
        auto& into = *other;
        blend(into.embedding, std::min(into.samples, sampleWeightCap), from.embedding, std::min(from.samples, sampleWeightCap));
        into.samples += from.samples;
        into.male += from.male;
        into.female += from.female;
        if (!into.genderSet) into.genderSet = from.genderSet;
        if (into.windowsVoice.isEmpty()) into.windowsVoice = from.windowsVoice;
        if (into.elevenVoice.isEmpty()) into.elevenVoice = from.elevenVoice;
        if (into.clonedVoice.isEmpty() && !from.cloning) {
            into.clonedVoice = from.clonedVoice;
            if (!into.clonedVoice.isEmpty()) into.elevenVoice = into.clonedVoice;
        }
        if (into.remixedVoice.isEmpty()) into.remixedVoice = from.remixedVoice;
        // Its clips join the other's, on disk too; a cloned character takes none.
        if (!into.clonedVoice.isEmpty() && !into.reclone) {
            clearCloneClips(from);
        } else {
            if (!from.name.isEmpty()) relinkClips(from, cloneAudio_.rename(from.name, into.name));
            for (auto& c : from.cloneClips) {
                into.cloneSamples += c.pcm.size();
                into.cloneClips.push_back(std::move(c));
            }
            from.cloneClips.clear();
            from.cloneSamples = 0;
            storeClips(into);
            trimCloneClips(into);
        }
        if (from.lastHeard > into.lastHeard || into.clip.empty()) {
            if (!from.clip.empty()) into.clip = from.clip;
            if (!from.lastLine.isEmpty()) into.lastLine = from.lastLine;
            into.lastHeard = std::max(into.lastHeard, from.lastHeard);
        }
        const int intoId = into.id, fromId = from.id;
        for (auto& line : lines_)
            if (line.voice == fromId) line.voice = intoId;
        if (currentId_ == fromId) currentId_ = intoId;
        eraseRow(row);
        if (const int intoRow = rowOf(intoId); intoRow >= 0) {
            maybeClone(voices_[size_t(intoRow)]);
            refreshRow(intoRow);
        }
    } else {
        auto& v = voices_[size_t(row)];
        const auto old = v.name;
        v.name = clean;
        if (clean.isEmpty() && v.number == 0) v.number = nextNumber_++;
        // Its clips follow the name on disk; a detected voice again keeps them in memory only.
        if (clean.isEmpty()) {
            cloneAudio_.clear(old);
            for (auto& c : v.cloneClips) c.file.clear();
        } else if (!old.isEmpty()) {
            relinkClips(v, cloneAudio_.rename(old, clean));
        } else {
            storeClips(v);
        }
        assignVoices(v); // the name may tell the gender
        maybeClone(v);   // named now: it may have heard enough already
        refreshRow(row);
    }
    if (const int current = rowOf(currentId_); current >= 0) lastSpeaker_ = label(voices_[size_t(current)]);
    save();
    emit voicesChanged();
    emit speakerChanged();
}

void CharacterVoices::playVoice(int row) {
    if (row < 0 || size_t(row) >= voices_.size()) return;
    const auto& v = voices_[size_t(row)];
    player_->cancel();
    if (v.clip.empty()) {
        // No clip of the original voice (it is kept in memory only): the
        // character's speech voice reads its last line or a sample instead.
        setPlaying(-1);
        if (previewId_ == v.id && previewVoice_.isEmpty()) stopPreview();
        else previewOf(v);
        return;
    }
    if (v.id == playingId_ || v.id == pendingPlayId_ || v.clip.empty()) {
        pendingPlayId_ = -1;
        setPlaying(-1);
        return;
    }
    {
        std::lock_guard lock(clipSlot_->mutex);
        clipSlot_->pcm = v.clip;
    }
    pendingPlayId_ = v.id;
    player_->speak(L"clip");
}

void CharacterVoices::setPlaying(int id) {
    if (id >= 0 && id != pendingPlayId_) return; // a stale "started" after a stop
    if (playingId_ == id) return;
    const int previous = rowOf(playingId_);
    playingId_ = id;
    if (id < 0) pendingPlayId_ = -1;
    refreshRow(previous);
    refreshRow(rowOf(id));
}

void CharacterVoices::removeVoice(int row) {
    if (row < 0 || size_t(row) >= voices_.size()) return;
    const bool named = !voices_[size_t(row)].name.isEmpty();
    if (named) cloneAudio_.clear(voices_[size_t(row)].name);
    eraseRow(row);
    if (named) save();
    emit voicesChanged();
    emit speakerChanged();
}

void CharacterVoices::clearUnnamed() {
    for (int row = int(voices_.size()) - 1; row >= 0; --row)
        if (voices_[size_t(row)].name.isEmpty()) eraseRow(row);
    emit voicesChanged();
    emit speakerChanged();
}

void CharacterVoices::setWindowsVoice(int row, const QString& id) {
    if (row < 0 || size_t(row) >= voices_.size()) return;
    voices_[size_t(row)].windowsVoice = id.left(512);
    voices_[size_t(row)].autoVoice = false;
    refreshRow(row);
    save();
}

void CharacterVoices::setElevenVoice(int row, const QString& id) {
    if (row < 0 || size_t(row) >= voices_.size()) return;
    voices_[size_t(row)].elevenVoice = id.left(64);
    voices_[size_t(row)].autoVoice = false;
    refreshRow(row);
    save();
}

void CharacterVoices::setPiperVoice(int row, const QString& id) {
    if (row < 0 || size_t(row) >= voices_.size()) return;
    voices_[size_t(row)].piperVoice = id.left(32);
    voices_[size_t(row)].autoVoice = false;
    refreshRow(row);
    save();
}

void CharacterVoices::setPiperVoices(bool baseInstalled, bool extrasInstalled, bool moreInstalled) {
    piperVoices_.clear();
    piperChoices_.clear();
    // A voice that no longer exists (the MLS voices of an earlier version) is
    // picked again: automatically, or the default one for a voice set by hand.
    bool dropped = false;
    for (auto& v : voices_)
        if (!v.piperVoice.isEmpty() && !asr::piperVoice(v.piperVoice.toStdString())) {
            v.piperVoice.clear();
            dropped = true;
        }
    piperVoices_ << QVariantMap{{"id", QString{}}, {"label", QString{}}};
    if (baseInstalled) {
        for (const auto& v : asr::piperVoices()) {
            if ((v.pack() == 0 && !extrasInstalled) || (v.pack() == 1 && !moreInstalled)) continue;
            const auto id = QString::fromLatin1(v.id);
            piperVoices_ << QVariantMap{{"id", id}, {"label", QString::fromLatin1(v.name)}, {"gender", v.gender},
                                        {"languages", QStringList{QStringLiteral("fr")}}, {"locale", QStringLiteral("fr-FR")},
                                        {"model", v.asset}};
            piperChoices_.push_back({id, v.gender});
        }
    }
    assignAll();
    if (dropped) save();
    emit changed();
}

// The Piper voice used least at this pitch (lines without a name use Siwis).
QString CharacterVoices::pickPiperVoice(int g, int forId, double pitch) const {
    std::vector<const WindowsChoice*> pool;
    for (const auto& c : piperChoices_)
        if (g == gender::Unknown || c.gender == g) pool.push_back(&c);
    if (pool.empty())
        for (const auto& c : piperChoices_) pool.push_back(&c);
    QString best;
    int bestUse = INT_MAX;
    for (const auto* c : pool) {
        int use = c->id == u"siwis" && std::abs(pitch - 1.0) < 0.06 ? 1 : 0;
        for (const auto& v : voices_)
            if (v.id != forId && (v.piperVoice.isEmpty() ? QStringLiteral("siwis") : v.piperVoice) == c->id &&
                std::abs(v.pitch - pitch) < 0.06) ++use;
        if (use < bestUse) { bestUse = use; best = c->id; }
    }
    return best;
}

void CharacterVoices::setGender(int row, int value) {
    if (row < 0 || size_t(row) >= voices_.size()) return;
    auto& v = voices_[size_t(row)];
    value = std::clamp(value, 0, 2);
    if (v.genderSet == value) return;
    v.genderSet = value;
    // Saying who the character is asks for a voice that fits again.
    v.autoVoice = true;
    assignVoices(v);
    refreshRow(row);
    save();
    // Its cloned voices take its gender in the voice lists.
    if (!v.clonedVoice.isEmpty() || !v.remixedVoice.isEmpty()) emit changed();
}

QVariantList CharacterVoices::elevenVoices() const {
    QVariantList out = elevenVoices_;
    for (auto& entry : out) {
        auto m = entry.toMap();
        if (!m.value(QStringLiteral("clone")).toBool() || m.value(QStringLiteral("gender")).toInt() != 0) continue;
        const auto id = m.value(QStringLiteral("id")).toString();
        // Its character: the one it reads, else by its name ("Veyra · Jason 2", an
        // earlier clone that a new one took over from).
        const auto named = m.value(QStringLiteral("name")).toString();
        auto owner = std::ranges::find_if(voices_, [&](const Voice& v) { return v.clonedVoice == id || v.remixedVoice == id; });
        if (owner == voices_.end())
            owner = std::ranges::find_if(voices_, [&](const Voice& v) {
                const auto base = clonePrefix + v.name;
                return !v.name.isEmpty() && (named == base || named.startsWith(base + u' '));
            });
        if (owner == voices_.end()) continue;
        m.insert(QStringLiteral("gender"), genderOf(*owner));
        entry = m;
    }
    return out;
}

void CharacterVoices::setTune(int row, double pitch, double rate, double stability, double style) {
    if (row < 0 || size_t(row) >= voices_.size()) return;
    auto& v = voices_[size_t(row)];
    const auto clampOr = [](double x, double low, double high, double fallback) {
        return std::isfinite(x) ? std::clamp(x, low, high) : fallback;
    };
    v.pitch = clampOr(pitch, 0.5, 1.5, 1.0);
    v.rate = clampOr(rate, 0.5, 2.0, 1.0);
    v.stability = stability < 0 ? -1.0 : clampOr(stability, 0.0, 1.0, -1.0);
    v.style = style < 0 ? -1.0 : clampOr(style, 0.0, 1.0, -1.0);
    v.autoVoice = false; // tuned by hand: automatic voices leave it alone
    refreshRow(row);
    save();
}

void CharacterVoices::setGain(int row, double gain) {
    if (row < 0 || size_t(row) >= voices_.size()) return;
    auto& v = voices_[size_t(row)];
    v.gain = std::isfinite(gain) ? std::clamp(gain, 0.0, 5.0) : 1.0;
    refreshRow(row);
    save();
}

void CharacterVoices::previewVoiceAs(int row, const QString& voiceId) {
    if (row < 0 || size_t(row) >= voices_.size()) return;
    // A copy of the character with that voice for every engine: the engine in use reads it.
    auto v = voices_[size_t(row)];
    v.windowsVoice = v.elevenVoice = v.piperVoice = voiceId.left(512);
    // The same voice again stops it.
    if (previewId_ == v.id && previewVoice_ == v.elevenVoice) {
        stopPreview();
        return;
    }
    previewOf(v, v.elevenVoice);
}

void CharacterVoices::previewVoice(int row) {
    if (row < 0 || size_t(row) >= voices_.size()) return;
    previewOf(voices_[size_t(row)]);
}

void CharacterVoices::previewListVoice(const QString& voiceId) {
    if (voiceId.isEmpty()) return;
    if (previewId_ == kListPreview && previewVoice_ == voiceId) {
        stopPreview();
        return;
    }
    // A character of its own: the voice reads a sample with its name.
    Voice v;
    v.id = kListPreview;
    v.name = elevenVoiceName(voiceId);
    v.windowsVoice = v.elevenVoice = v.piperVoice = voiceId.left(512);
    previewOf(v, voiceId);
}

void CharacterVoices::stopPreview() {
    if (previewId_ == -1) return;
    endPreview();
    emit stopSpeechRequested();
}

void CharacterVoices::endPreview() {
    previewGuard_.stop();
    if (previewId_ == -1) return;
    previewId_ = -1;
    previewVoice_.clear();
    previewStarted_ = false;
    emit previewChanged();
}

void CharacterVoices::voiceSpeaking(bool speaking) {
    if (previewId_ == -1) return;
    if (speaking) previewStarted_ = true;
    else if (previewStarted_) endPreview();
}

void CharacterVoices::previewOf(const Voice& v, const QString& voiceId) {
    auto text = v.lastLine;
    if (text.isEmpty()) {
        // A sample in the language the voices read, not the interface language.
        const auto primary = language_.section(u'-', 0, 0).toLower();
        const auto who = label(v);
        text = primary == u"fr" ? QStringLiteral("Bonjour, je suis %1. Voici ma voix.").arg(who)
             : primary == u"es" ? QStringLiteral("Hola, soy %1. Esta es mi voz.").arg(who)
             : primary == u"de" ? QStringLiteral("Hallo, ich bin %1. Das ist meine Stimme.").arg(who)
             : primary == u"it" ? QStringLiteral("Ciao, sono %1. Questa è la mia voce.").arg(who)
             : primary == u"pt" ? QStringLiteral("Olá, eu sou %1. Esta é a minha voz.").arg(who)
             : primary == u"zh" ? QStringLiteral("你好，我是%1。这是我的声音。").arg(who)
             : primary == u"ja" ? QStringLiteral("こんにちは、%1です。これが私の声です。").arg(who)
             : QStringLiteral("Hello, I am %1. This is my voice.").arg(who);
    }
    player_->cancel();
    setPlaying(-1);
    previewId_ = v.id;
    previewVoice_ = voiceId;
    previewStarted_ = false;
    previewGuard_.start();
    emit previewChanged();
    emit previewRequested(text, windowsKey(v), elevenKey(v), piperKey(v));
}

void CharacterVoices::setAutoVoices(bool value) {
    if (autoVoices_ == value) return;
    autoVoices_ = value;
    if (value) assignAll();
    save();
    emit changed();
}

int CharacterVoices::genderOf(const Voice& v) const {
    if (v.genderSet) return v.genderSet;
    double male = v.male, female = v.female;
    switch (gender::ofName(v.name)) {
    case gender::Male: male += 3; break;
    case gender::Female: female += 3; break;
    default: break;
    }
    if (male - female >= 2) return gender::Male;
    if (female - male >= 2) return gender::Female;
    return gender::Unknown;
}

namespace {
// The same Windows voice, lower and higher, as more voices to hand out.
constexpr double windowsPitches[] = {1.0, 0.85, 1.15, 0.75, 1.25};
}

// The least used voice of the gender (any voice when none fits). Lines without
// a name are read with the default voice, so it counts as used once.
std::pair<QString, double> CharacterVoices::pickWindowsVoice(int g, int forId) const {
    std::vector<const WindowsChoice*> pool;
    for (const auto& c : windowsChoices_)
        if (g == gender::Unknown || c.gender == g) pool.push_back(&c);
    const bool fallback = pool.empty();
    if (fallback)
        for (const auto& c : windowsChoices_) pool.push_back(&c);
    if (pool.empty()) return {QString{}, 1.0};
    std::vector<double> pitches(std::begin(windowsPitches), std::end(windowsPitches));
    // A man read by a woman's voice (or the other way) sounds closer pitched down (up).
    if (fallback) std::ranges::sort(pitches, [g](double a, double b) { return g == gender::Male ? a < b : a > b; });
    // Same voice and about the same pitch sounds like the same character.
    const auto same = [](const QString& a, double pa, const QString& b, double pb) { return a == b && std::abs(pa - pb) < 0.06; };
    std::pair<QString, double> best{QString{}, 1.0};
    int bestUse = INT_MAX;
    for (const double pitch : pitches) {
        for (const auto* c : pool) {
            int use = same(c->id, pitch, windowsDefault_, 1.0) ? 1 : 0;
            for (const auto& v : voices_)
                if (v.id != forId && same(v.windowsVoice.isEmpty() ? windowsDefault_ : v.windowsVoice, v.pitch, c->id, pitch)) ++use;
            if (use < bestUse) { bestUse = use; best = {c->id, pitch}; }
        }
    }
    return best;
}

QString CharacterVoices::pickElevenVoice(int g, int forId) const {
    QStringList pool;
    // A character's cloned voice is never handed to another character.
    for (const auto& entry : elevenVoices_) {
        const auto m = entry.toMap();
        const auto id = m.value(QStringLiteral("id")).toString();
        if (m.value(QStringLiteral("clone")).toBool() || isCloneId(id)) continue;
        if (g == gender::Unknown || m.value(QStringLiteral("gender")).toInt() == g) pool << id;
    }
    if (pool.isEmpty())
        for (const auto& entry : elevenVoices_) {
            const auto m = entry.toMap();
            const auto id = m.value(QStringLiteral("id")).toString();
            if (!m.value(QStringLiteral("clone")).toBool() && !isCloneId(id)) pool << id;
        }
    QString best;
    int bestUse = INT_MAX;
    for (const auto& id : pool) {
        int use = id == elevenDefault_ ? 1 : 0;
        for (const auto& v : voices_)
            if (v.id != forId && (v.elevenVoice.isEmpty() ? elevenDefault_ : v.elevenVoice) == id) ++use;
        if (use < bestUse) { bestUse = use; best = id; }
    }
    return best;
}

bool CharacterVoices::assignVoices(Voice& v) {
    if (!autoVoices_ || !v.autoVoice || !enabled_) return false;
    const int g = genderOf(v);
    const bool regender = v.assignedFor != g;
    bool changed = false;
    if (!windowsChoices_.empty() && (regender || v.windowsVoice.isEmpty())) {
        const auto [id, pitch] = pickWindowsVoice(g, v.id);
        if (id != v.windowsVoice || pitch != v.pitch) { v.windowsVoice = id; v.pitch = pitch; changed = true; }
    }
    if (!piperChoices_.empty() && (regender || v.piperVoice.isEmpty())) {
        const auto id = pickPiperVoice(g, v.id, v.pitch);
        if (id != v.piperVoice) { v.piperVoice = id; changed = true; }
    }
    if (!v.clonedVoice.isEmpty()) {
        // The character's own cloned voice wins over any automatic pick.
        if (v.elevenVoice.isEmpty()) { v.elevenVoice = v.clonedVoice; changed = true; }
    } else if (!elevenVoices_.isEmpty() && (regender || v.elevenVoice.isEmpty())) {
        const auto id = pickElevenVoice(g, v.id);
        if (id != v.elevenVoice) { v.elevenVoice = id; changed = true; }
    }
    if (regender) {
        v.assignedFor = g;
        changed = true; // the gender shown changed
    }
    return changed;
}

void CharacterVoices::assignAll() {
    bool any = false;
    for (size_t i = 0; i < voices_.size(); ++i)
        if (assignVoices(voices_[i])) { refreshRow(int(i)); any = any || !voices_[i].name.isEmpty(); }
    if (any) save();
}

void CharacterVoices::setLanguage(const QString& language) {
    language_ = language;
    windowsVoices_.clear();
    windowsChoices_.clear();
    windowsDefault_.clear();
    // The label of the default entry is the dialog's ("Default", translated there).
    windowsVoices_ << QVariantMap{{"id", QString{}}, {"label", QString{}}};
    const auto installed = SpeechVoice::windowsVoices(language.toStdWString());
    const auto defaultName = QString::fromStdWString(SpeechVoice::windowsVoiceNameFor(language.toStdWString()));
    // Every installed voice can be picked (the dialog filters by language);
    // automatic voices come from the target language only.
    for (const auto& v : SpeechVoice::windowsVoices({})) {
        const auto tag = QString::fromStdWString(v.language);
        // The language and gender show as badges in the list.
        windowsVoices_ << QVariantMap{{"id", QString::fromStdWString(v.id)},
                                      {"label", QString::fromStdWString(v.name)},
                                      {"gender", v.gender},
                                      {"languages", QStringList{tag.section(u'-', 0, 0).toLower()}},
                                      {"locale", tag}};
    }
    for (const auto& v : installed) {
        windowsChoices_.push_back({QString::fromStdWString(v.id), v.gender});
        if (windowsDefault_.isEmpty() && QString::fromStdWString(v.name) == defaultName) windowsDefault_ = windowsChoices_.back().id;
    }
    assignAll();
    emit changed();
}

bool CharacterVoices::saveElevenKey(const QString& key) {
    const auto trimmed = key.trimmed();
    // Keys are printable ASCII; anything else is a paste mistake.
    if (trimmed.isEmpty() || trimmed.size() > 256 ||
        std::ranges::any_of(trimmed, [](QChar c) { return c.unicode() < 0x21 || c.unicode() > 0x7e; })) {
        elevenStatus_ = tr("API 密钥格式不正确");
        emit changed();
        return false;
    }
    if (!elevenlabs::saveKey(trimmed.toStdString())) {
        elevenStatus_ = tr("无法保存到 Windows 凭据管理器");
        emit changed();
        return false;
    }
    elevenKey_ = trimmed.toStdString();
    emit elevenChanged();
    refreshElevenVoices();
    // Maybe another account: its usage is read from scratch.
    stopUsage();
    refreshElevenUsage();
    usageTick_.start();
    return true;
}

void CharacterVoices::forgetElevenKey() {
    elevenlabs::forgetKey();
    elevenKey_.clear();
    elevenVoices_.clear();
    elevenStatus_.clear();
    stopUsage();
    emit elevenChanged();
    emit changed();
}

// --- ElevenLabs usage -------------------------------------------------------

void CharacterVoices::refreshElevenUsage() {
    if (elevenKey_.empty() || usage_.busy) return;
    QNetworkRequest request(QUrl(QStringLiteral("https://api.elevenlabs.io/v1/user/subscription")));
    request.setRawHeader("xi-api-key", QByteArray::fromStdString(elevenKey_));
    request.setTransferTimeout(10000);
    usage_.busy = true;
    usage_.readCharacters = elevenSent_->characters.load();
    usage_.readAt = usageClock_.elapsed();
    emit usageChanged();
    auto* reply = network_.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation = usage_.generation] {
        reply->deleteLater();
        if (generation != usage_.generation) return;
        usage_.busy = false;
        const auto code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto json = QJsonDocument::fromJson(reply->readAll()).object();
        if (reply->error() != QNetworkReply::NoError || code != 200) {
            // A key limited to some permissions needs "User: read" for this one.
            const auto status = json.value(QStringLiteral("detail")).toObject().value(QStringLiteral("status")).toString();
            usage_.error = status == u"missing_permissions"
                ? tr("此 API 密钥无权读取用量（请在 ElevenLabs 为密钥开启 User 读取权限）")
                : code == 401 ? tr("ElevenLabs 拒绝了此 API 密钥") : tr("无法连接 ElevenLabs（HTTP %1）").arg(code);
            log::warn("live-voice", std::format("elevenlabs subscription http={} network={}", code, int(reply->error())));
            emit usageChanged();
            return;
        }
        const auto used = qint64(json.value(QStringLiteral("character_count")).toDouble());
        // A new billing period began: what was used before it stays counted.
        if (usage_.known && used < usage_.used) {
            usage_.carried += usage_.used - usage_.first;
            usage_.first = 0;
        }
        if (usage_.first < 0) usage_.first = used;
        usage_.used = used;
        usage_.limit = qint64(json.value(QStringLiteral("character_limit")).toDouble());
        usage_.resetAt = qint64(json.value(QStringLiteral("next_character_count_reset_unix")).toDouble());
        usage_.tier = json.value(QStringLiteral("tier")).toString().left(40);
        usage_.invoice.clear();
        const auto invoice = json.value(QStringLiteral("next_invoice")).toObject();
        if (invoice.contains(QStringLiteral("amount_due_cents"))) {
            const auto currency = json.value(QStringLiteral("currency")).toString().toUpper().left(8);
            usage_.invoice = QLocale().toString(invoice.value(QStringLiteral("amount_due_cents")).toDouble() / 100.0, 'f', 2) +
                (currency.isEmpty() ? QString{} : QStringLiteral(" ") + currency);
        }
        usage_.known = true;
        usage_.error.clear();
        emit usageChanged();
    });
}

void CharacterVoices::usageTick() {
    const auto sent = elevenSent_->characters.load();
    const auto now = usageClock_.elapsed();
    if (sent != usage_.seenCharacters) {
        usage_.seenCharacters = sent;
        usage_.changedAt = now;
        emit usageChanged();
        return;
    }
    // Lines were read since the account was last looked at: look again once
    // they are done (a few quiet seconds), at most every 20 s.
    if (sent != usage_.readCharacters && now - usage_.changedAt >= 4000 && now - usage_.readAt >= 20000)
        refreshElevenUsage();
}

void CharacterVoices::stopUsage() {
    usageTick_.stop();
    const auto generation = usage_.generation + 1;
    usage_ = {};
    usage_.generation = generation;
    usage_.seenCharacters = elevenSent_->characters.load();
    emit usageChanged();
}

QVariantMap CharacterVoices::elevenUsage() const {
    const bool known = usage_.known;
    return {
        {QStringLiteral("known"), known},
        {QStringLiteral("busy"), usage_.busy},
        {QStringLiteral("error"), usage_.error},
        {QStringLiteral("used"), double(usage_.used)},
        {QStringLiteral("limit"), double(usage_.limit)},
        {QStringLiteral("left"), double(std::max<qint64>(0, usage_.limit - usage_.used))},
        {QStringLiteral("fraction"), known && usage_.limit > 0
            ? std::clamp(double(usage_.used) / double(usage_.limit), 0.0, 1.0) : -1.0},
        {QStringLiteral("session"), known ? double(usage_.carried + usage_.used - usage_.first) : -1.0},
        {QStringLiteral("sent"), double(elevenSent_->characters.load())},
        {QStringLiteral("reset"), known && usage_.resetAt > 0
            ? QLocale().toString(QDateTime::fromSecsSinceEpoch(usage_.resetAt).date(), QLocale::ShortFormat) : QString{}},
        {QStringLiteral("tier"), usage_.tier},
        {QStringLiteral("invoice"), usage_.invoice},
    };
}

void CharacterVoices::refreshElevenVoices() {
    if (elevenKey_.empty()) return;
    QNetworkRequest request(QUrl(QStringLiteral("https://api.elevenlabs.io/v1/voices")));
    request.setRawHeader("xi-api-key", QByteArray::fromStdString(elevenKey_));
    request.setTransferTimeout(10000);
    elevenStatus_ = tr("正在读取 ElevenLabs 语音…");
    emit changed();
    auto* reply = network_.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        const auto code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError || code != 200) {
            elevenStatus_ = code == 401 ? tr("ElevenLabs 拒绝了此 API 密钥") : tr("无法连接 ElevenLabs（HTTP %1）").arg(code);
            log::warn("live-voice", std::format("elevenlabs voices http={} network={}", code, int(reply->error())));
            emit changed();
            return;
        }
        elevenVoices_.clear();
        const auto voices = QJsonDocument::fromJson(reply->readAll()).object().value(QStringLiteral("voices")).toArray();
        std::map<QString, int> perLanguage;
        for (const auto& entry : voices) {
            const auto v = entry.toObject();
            const auto labels = v.value(QStringLiteral("labels")).toObject();
            QStringList traits;
            // Gender and accent are badges in the list.
            for (const auto* key : {"age"}) {
                const auto t = labels.value(QLatin1String(key)).toString();
                if (!t.isEmpty()) traits << t;
            }
            auto label = v.value(QStringLiteral("name")).toString().left(60);
            if (!traits.isEmpty()) label += QStringLiteral(" · ") + traits.join(QStringLiteral(", "));
            const auto g = labels.value(QStringLiteral("gender")).toString().toLower();
            // The voice's own language. Multilingual voices are "verified" in many
            // languages, French included, so that list says nothing about how a voice
            // sounds: the language label, else the accent, else a single verified language.
            QString native = labels.value(QStringLiteral("language")).toString().section(u'-', 0, 0).toLower().left(8);
            if (native.isEmpty()) native = languageOfAccent(labels.value(QStringLiteral("accent")).toString());
            const auto verified = v.value(QStringLiteral("verified_languages")).toArray();
            if (native.isEmpty() && !verified.isEmpty())
                native = verified.first().toObject().value(QStringLiteral("language")).toString().section(u'-', 0, 0).toLower().left(8);
            const QStringList languages = native.isEmpty() ? QStringList{} : QStringList{native};
            // Its region for the badge: the locale it was verified in, else its accent ("american" -> US).
            QString locale;
            for (const auto& l : verified) {
                const auto o = l.toObject();
                if (o.value(QStringLiteral("language")).toString().section(u'-', 0, 0).toLower() == native)
                    locale = o.value(QStringLiteral("locale")).toString().left(16);
                if (!locale.isEmpty()) break;
            }
            if (locale.isEmpty()) locale = localeOfAccent(labels.value(QStringLiteral("accent")).toString());
            if (locale.isEmpty()) locale = native;
            ++perLanguage[native.isEmpty() ? QStringLiteral("?") : native];
            const bool clone = v.value(QStringLiteral("name")).toString().startsWith(clonePrefix);
            elevenVoices_ << QVariantMap{{"id", v.value(QStringLiteral("voice_id")).toString().left(64)}, {"label", label},
                                         {"gender", g == u"male" ? int(gender::Male) : g == u"female" ? int(gender::Female) : 0},
                                         {"languages", languages}, {"locale", locale}, {"clone", clone},
                                         {"name", v.value(QStringLiteral("name")).toString().left(100)}};
        }
        if (elevenDefault_.isEmpty() && !elevenVoices_.isEmpty()) {
            elevenDefault_ = elevenVoices_.first().toMap().value(QStringLiteral("id")).toString();
            save();
            emit elevenChanged();
        }
        std::string languageCounts;
        for (const auto& [code, count] : perLanguage) languageCounts += std::format(" {}={}", code.toStdString(), count);
        log::info("live-voice", std::format("elevenlabs voices={} languages:{}", elevenVoices_.size(), languageCounts));
        elevenStatus_ = tr("%1 个 ElevenLabs 语音").arg(elevenVoices_.size());
        assignAll();
        emit changed();
    });
}

void CharacterVoices::setElevenDefaultVoice(const QString& id) {
    if (elevenDefault_ == id) return;
    elevenDefault_ = id.left(64);
    save();
    emit elevenChanged();
    emit changed();
}

QString CharacterVoices::elevenVoiceName(const QString& id) const {
    for (const auto& entry : elevenVoices_) {
        const auto v = entry.toMap();
        if (v.value(QStringLiteral("id")).toString() == id) return v.value(QStringLiteral("label")).toString().section(u'·', 0, 0).trimmed();
    }
    return {};
}

// --- voice cloning ----------------------------------------------------------

namespace {
// 16 kHz mono 16-bit WAV of the clips, a short silence between them.
QByteArray cloneWav(const std::vector<const std::vector<int16_t>*>& clips) {
    constexpr size_t gap = size_t(asr::sampleRate) / 5;
    size_t samples = 0;
    for (const auto* c : clips) samples += c->size() + gap;
    const auto dataBytes = uint32_t(samples * sizeof(int16_t));
    QByteArray wav;
    wav.reserve(int(44 + dataBytes));
    const auto u32 = [&](uint32_t x) { for (int i = 0; i < 4; ++i) wav.append(char((x >> (8 * i)) & 0xff)); };
    const auto u16 = [&](uint16_t x) { wav.append(char(x & 0xff)); wav.append(char(x >> 8)); };
    wav.append("RIFF", 4); u32(36 + dataBytes); wav.append("WAVE", 4);
    wav.append("fmt ", 4); u32(16); u16(1); u16(1); u32(asr::sampleRate); u32(asr::sampleRate * 2); u16(2); u16(16);
    wav.append("data", 4); u32(dataBytes);
    const QByteArray silence(int(gap * sizeof(int16_t)), '\0');
    for (const auto* c : clips) {
        wav.append(reinterpret_cast<const char*>(c->data()), qsizetype(c->size() * sizeof(int16_t)));
        wav.append(silence);
    }
    return wav;
}

QHttpPart formField(const char* name, const QByteArray& value) {
    QHttpPart part;
    part.setHeader(QNetworkRequest::ContentDispositionHeader, QStringLiteral("form-data; name=\"%1\"").arg(QLatin1String(name)));
    part.setBody(value);
    return part;
}

bool validElevenId(const QString& id) {
    return !id.isEmpty() && id.size() <= 64 &&
        std::ranges::all_of(id, [](QChar c) { return c.isDigit() || (c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z'); });
}
}

int CharacterVoices::maxCloneSeconds() { return maxCloneSecondsValue; }

void CharacterVoices::setCloneSeconds(int value) {
    value = std::clamp(value, 30, maxCloneSecondsValue);
    if (cloneSeconds_ == value) return;
    cloneSeconds_ = value;
    for (auto& v : voices_) maybeClone(v);
    save();
    emit changed();
}

void CharacterVoices::setAutoClone(bool value) {
    if (autoClone_ == value) return;
    autoClone_ = value;
    if (value)
        for (auto& v : voices_) maybeClone(v);
    save();
    emit changed();
}

void CharacterVoices::setCloneAfter(int value) {
    value = std::clamp(value, 5, 200);
    if (cloneAfter_ == value) return;
    cloneAfter_ = value;
    save();
    emit changed();
}

bool CharacterVoices::isCloneId(const QString& id) const {
    return !id.isEmpty() && std::ranges::any_of(voices_, [&](const Voice& v) { return v.clonedVoice == id; });
}

int CharacterVoices::cloneStateOf(const Voice& v) const {
    if (v.cloning) return CloneUploading;
    if (!v.clonedVoice.isEmpty()) return v.reclone ? CloneRecollecting : CloneDone;
    if (v.cloneFailed) return CloneFailed;
    return v.cloneClips.empty() ? CloneNone : CloneCollecting;
}

void CharacterVoices::keepCloneClip(Voice& v, const std::vector<float>& clip) {
    // Only while a clone can still be made: an ElevenLabs key, no clone yet (or a new one asked for).
    if (elevenKey_.empty() || (!v.clonedVoice.isEmpty() && !v.reclone) || v.cloning || clip.size() < goodClipSamples) return;
    std::vector<int16_t> pcm(clip.size());
    for (size_t i = 0; i < clip.size(); ++i) pcm[i] = int16_t(std::lround(std::clamp(clip[i], -1.0f, 1.0f) * 32767.0f));
    v.cloneSamples += pcm.size();
    v.cloneClips.push_back({std::move(pcm), {}});
    storeClips(v);
    trimCloneClips(v);
}

void CharacterVoices::storeClips(Voice& v) {
    if (v.name.isEmpty()) return;
    QStringList evicted;
    for (auto& c : v.cloneClips)
        if (c.file.isEmpty()) c.file = cloneAudio_.add(v.name, c.pcm, &evicted);
    dropEvicted(evicted);
}

void CharacterVoices::trimCloneClips(Voice& v) {
    while (v.cloneClips.size() > 1 && (v.cloneSamples > maxCloneSamples || v.cloneClips.size() > maxCloneClips)) {
        v.cloneSamples -= v.cloneClips.front().pcm.size();
        cloneAudio_.remove(v.cloneClips.front().file);
        v.cloneClips.pop_front();
    }
}

void CharacterVoices::dropEvicted(const QStringList& files) {
    if (files.isEmpty()) return;
    for (size_t row = 0; row < voices_.size(); ++row) {
        auto& v = voices_[row];
        const auto before = v.cloneClips.size();
        std::erase_if(v.cloneClips, [&](const CloneClip& c) {
            if (c.file.isEmpty() || !files.contains(c.file)) return false;
            v.cloneSamples -= c.pcm.size();
            return true;
        });
        if (v.cloneClips.size() != before) refreshRow(int(row));
    }
}

void CharacterVoices::relinkClips(Voice& v, const std::vector<std::pair<QString, QString>>& moved) {
    for (auto& c : v.cloneClips)
        for (const auto& [from, to] : moved)
            if (c.file == from) { c.file = to; break; }
}

void CharacterVoices::clearCloneClips(Voice& v) {
    if (!v.name.isEmpty()) cloneAudio_.clear(v.name);
    v.cloneClips.clear();
    v.cloneSamples = 0;
}

QString CharacterVoices::cloneName(const QString& name) const {
    const auto base = clonePrefix + name;
    int last = 0;
    for (const auto& entry : elevenVoices_) {
        const auto voice = entry.toMap().value(QStringLiteral("name")).toString();
        if (voice == base) {
            last = std::max(last, 1);
        } else if (voice.startsWith(base + u' ')) {
            bool number = false;
            const int n = voice.mid(base.size() + 1).toInt(&number);
            if (number && n > 1) last = std::max(last, n);
        }
    }
    return last == 0 ? base : base + u' ' + QString::number(last + 1);
}

void CharacterVoices::maybeClone(Voice& v) {
    // Named characters only: unnamed voices are per session and may be noise.
    // A failed clone is not retried automatically (plan limits, rejected audio).
    // A new clone asked for by the user only waits for its audio.
    if (!enabled_ || elevenKey_.empty() || v.name.isEmpty() || v.cloning) return;
    if (v.reclone) {
        if (!v.cloneFailed && v.cloneSamples >= size_t(asr::sampleRate) * cloneSeconds_) startClone(v);
        return;
    }
    if (!autoClone_ || !v.clonedVoice.isEmpty() || v.cloneFailed) return;
    if (int(v.cloneClips.size()) < cloneAfter_ || v.cloneSamples < size_t(asr::sampleRate) * cloneSeconds_) return;
    startClone(v);
}

void CharacterVoices::cloneVoice(int row) {
    if (row < 0 || size_t(row) >= voices_.size()) return;
    auto& v = voices_[size_t(row)];
    if (elevenKey_.empty()) {
        elevenStatus_ = tr("请先保存 ElevenLabs API 密钥");
        emit changed();
        return;
    }
    if (v.name.isEmpty() || v.cloning || (!v.clonedVoice.isEmpty() && !v.reclone)) return;
    // ElevenLabs needs some audio to work with; a few seconds give a poor copy.
    if (v.cloneSamples < size_t(asr::sampleRate) * manualCloneSeconds) {
        elevenStatus_ = tr("%1 的录音太少（至少需要 10 秒）").arg(v.name);
        emit changed();
        return;
    }
    v.cloneFailed = false;
    startClone(v);
}

void CharacterVoices::startClone(Voice& v) {
    v.cloning = true;
    const int id = v.id;
    const auto name = v.name;
    const auto seconds = double(v.cloneSamples) / double(asr::sampleRate);
    auto* multi = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    multi->append(formField("name", cloneName(name).toUtf8()));
    multi->append(formField("description", QByteArrayLiteral("Cloned by Veyra live translation from programme audio")));
    // Game audio carries music and effects under the voice.
    multi->append(formField("remove_background_noise", QByteArrayLiteral("true")));
    // Files of about a minute each (~2 MB): up to five minutes stays far below
    // a per-file size limit.
    constexpr size_t filePerSamples = size_t(asr::sampleRate) * 60;
    std::vector<const std::vector<int16_t>*> group;
    size_t groupSamples = 0;
    int files = 0;
    const auto flush = [&] {
        if (group.empty()) return;
        QHttpPart file;
        file.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("audio/wav"));
        file.setHeader(QNetworkRequest::ContentDispositionHeader,
                       QStringLiteral("form-data; name=\"files\"; filename=\"voice%1.wav\"").arg(++files));
        file.setBody(cloneWav(group));
        multi->append(file);
        group.clear();
        groupSamples = 0;
    };
    for (const auto& c : v.cloneClips) {
        if (groupSamples + c.pcm.size() > filePerSamples) flush();
        group.push_back(&c.pcm);
        groupSamples += c.pcm.size();
    }
    flush();
    QNetworkRequest request(QUrl(QStringLiteral("https://api.elevenlabs.io/v1/voices/add")));
    request.setRawHeader("xi-api-key", QByteArray::fromStdString(elevenKey_));
    request.setTransferTimeout(120000);
    auto* reply = network_.post(request, multi);
    multi->setParent(reply);
    elevenStatus_ = tr("正在克隆 %1 的声音…").arg(name);
    log::info("live-voice", std::format("elevenlabs clone start clips={} files={} seconds={:.1f}", v.cloneClips.size(), files, seconds));
    refreshRow(rowOf(id));
    emit changed();
    connect(reply, &QNetworkReply::finished, this, [this, reply, id, name] {
        reply->deleteLater();
        const auto code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto body = reply->readAll();
        const auto voiceId = QJsonDocument::fromJson(body).object().value(QStringLiteral("voice_id")).toString();
        const int row = rowOf(id);
        const bool ok = reply->error() == QNetworkReply::NoError && code == 200 && validElevenId(voiceId);
        if (row < 0) {
            // The character was removed meanwhile; the voice stays on the account.
            if (ok) log::info("live-voice", "elevenlabs clone finished for a removed character");
            return;
        }
        auto& v = voices_[size_t(row)];
        v.cloning = false;
        const bool replacing = v.reclone && !v.clonedVoice.isEmpty();
        if (!ok) {
            // The audio stays (in memory and on disk) for another try with the
            // clone button; no automatic retry. A failed new clone keeps the old one.
            v.cloneFailed = true;
            // The body may echo request details; log the status only.
            log::warn("live-voice", std::format("elevenlabs clone http={} network={}", code, int(reply->error())));
            elevenStatus_ = code == 401 || code == 403
                ? tr("ElevenLabs 拒绝克隆 %1 的声音（套餐或密钥权限不支持，HTTP %2）").arg(name).arg(code)
                : tr("克隆 %1 的声音失败（HTTP %2）").arg(name).arg(code);
        } else {
            // The new clone reads the character where the old one did; the old
            // one stays on the account. The clips were sent: they go, and the
            // character records no more.
            v.reclone = false;
            v.cloneFailed = false;
            const auto old = replacing && v.clonedVoice != voiceId ? v.clonedVoice : QString{};
            if (!old.isEmpty() && v.elevenVoice == old) v.elevenVoice = voiceId;
            else if (old.isEmpty()) v.elevenVoice = voiceId;
            v.clonedVoice = voiceId;
            clearCloneClips(v);
            log::info("live-voice", "elevenlabs clone done");
            elevenStatus_ = tr("已克隆 %1 的声音，以后用它朗读").arg(name);
            save();
            refreshElevenVoices();
        }
        refreshRow(row);
        emit changed();
    });
}

void CharacterVoices::heardClip(const QString& name, const std::vector<float>& clip) {
    const auto key = nameKey(name);
    if (!enabled_ || key.isEmpty()) return;
    const auto it = std::ranges::find_if(voices_, [&](const Voice& v) { return nameKey(v.name) == key; });
    if (it == voices_.end()) return;
    keepCloneClip(*it, clip);
    const int row = int(it - voices_.begin());
    maybeClone(*it);
    refreshRow(row);
}

bool CharacterVoices::wantsCloneAudio() const {
    if (!enabled_ || elevenKey_.empty()) return false;
    // A new clone asked for by hand records even with automatic cloning off.
    if (std::ranges::any_of(voices_, [](const Voice& v) { return v.reclone; })) return true;
    if (!autoClone_) return false;
    if (int(voices_.size()) < maxVoices) return true; // a new character may still appear
    return std::ranges::any_of(voices_, [](const Voice& v) { return v.clonedVoice.isEmpty() && !v.cloneFailed; });
}

void CharacterVoices::recloneVoice(int row) {
    if (row < 0 || size_t(row) >= voices_.size()) return;
    auto& v = voices_[size_t(row)];
    if (v.clonedVoice.isEmpty() || v.cloning) return;
    // The current clone keeps reading meanwhile; the audio starts afresh.
    v.reclone = !v.reclone;
    v.cloneFailed = false;
    clearCloneClips(v);
    save();
    elevenStatus_ = v.reclone ? tr("正在为 %1 收集 %2 秒新录音，之后重新克隆").arg(v.name).arg(cloneSeconds_) : QString{};
    refreshRow(row);
    emit changed();
}

QString CharacterVoices::defaultAccent() const {
    // Prompts work best in English; the language is the one the voices read.
    const auto primary = language_.section(u'-', 0, 0).toLower();
    const auto name = primary == u"fr" ? QStringLiteral("French from France (Paris), standard metropolitan French")
                    : primary == u"es" ? QStringLiteral("Spanish from Spain, standard Castilian")
                    : primary == u"de" ? QStringLiteral("German from Germany, standard High German")
                    : primary == u"it" ? QStringLiteral("Italian from Italy, standard Italian")
                    : primary == u"pt" ? QStringLiteral("Brazilian Portuguese, standard accent")
                    : primary == u"ja" ? QStringLiteral("Japanese, standard Tokyo accent")
                    : primary == u"zh" ? QStringLiteral("Mandarin Chinese, standard accent")
                    : QStringLiteral("American English, neutral accent");
    return QStringLiteral("Native speaker of %1. Same voice, no foreign accent.").arg(name);
}

QVariantList CharacterVoices::remixPreviews() const {
    QVariantList out;
    for (const auto& r : remixVersions_) out.append(QVariantMap{{QStringLiteral("seconds"), r.seconds}});
    return out;
}

void CharacterVoices::cancelRemix() {
    if (remixPlaying_ >= 0) player_->cancel();
    remixId_ = -1;
    remixBusy_ = false;
    remixVersions_.clear();
    remixPlaying_ = -1;
    emit remixChanged();
}

void CharacterVoices::remixAccent(int row, const QString& accent) {
    if (row < 0 || size_t(row) >= voices_.size() || remixBusy_) return;
    const auto& v = voices_[size_t(row)];
    // The original clone carries the timbre best; a remix is made from it.
    const auto source = !v.clonedVoice.isEmpty() ? v.clonedVoice : v.remixedVoice;
    const auto description = accent.trimmed().left(500);
    if (elevenKey_.empty() || !validElevenId(source) || description.isEmpty()) return;
    cancelRemix();
    remixId_ = v.id;
    remixBusy_ = true;
    remixAccent_ = description;
    const auto who = label(v);
    // A sentence in the language read (100..1000 characters), else ElevenLabs writes one.
    QJsonObject body{{"voice_description", description}};
    if (language_.section(u'-', 0, 0).compare(u"fr", Qt::CaseInsensitive) == 0)
        body.insert(QStringLiteral("text"), QStringLiteral(
            "Bonjour, c'est %1. Voici ma voix avec un nouvel accent. Dis-moi si elle te plaît, "
            "ou si tu préfères qu'on en essaie une autre version.").arg(who));
    else
        body.insert(QStringLiteral("auto_generate_text"), true);
    QNetworkRequest request(QUrl(QStringLiteral("https://api.elevenlabs.io/v1/text-to-voice/%1/remix?output_format=pcm_16000")
                                     .arg(source)));
    request.setRawHeader("xi-api-key", QByteArray::fromStdString(elevenKey_));
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setTransferTimeout(120000);
    auto* reply = network_.post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    elevenStatus_ = tr("正在为 %1 生成新口音…").arg(who);
    log::info("live-voice", "elevenlabs remix start");
    emit remixChanged();
    emit changed();
    const int id = v.id;
    connect(reply, &QNetworkReply::finished, this, [this, reply, id, who] {
        reply->deleteLater();
        if (remixId_ != id || !remixBusy_) return; // cancelled meanwhile
        remixBusy_ = false;
        const auto code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto previews = QJsonDocument::fromJson(reply->readAll()).object().value(QStringLiteral("previews")).toArray();
        for (const auto& item : previews) {
            const auto o = item.toObject();
            const auto generated = o.value(QStringLiteral("generated_voice_id")).toString();
            const auto audio = QByteArray::fromBase64(o.value(QStringLiteral("audio_base_64")).toString().toLatin1());
            // Asked as raw 16 kHz PCM; anything else (mp3) would play as noise.
            const auto media = o.value(QStringLiteral("media_type")).toString();
            if (!media.isEmpty() && !media.contains(u"pcm", Qt::CaseInsensitive) && !media.contains(u"raw", Qt::CaseInsensitive)) {
                log::warn("live-voice", std::format("elevenlabs remix media={}", media.left(32).toStdString()));
                continue;
            }
            if (!validElevenId(generated) || audio.size() < 2) continue;
            RemixVersion r;
            r.generatedId = generated;
            r.pcm.resize(size_t(audio.size() / 2));
            std::memcpy(r.pcm.data(), audio.constData(), r.pcm.size() * 2);
            r.seconds = double(r.pcm.size()) / double(asr::sampleRate);
            remixVersions_.push_back(std::move(r));
        }
        if (code != 200 || remixVersions_.empty()) {
            // The body may echo request details; log the status only.
            log::warn("live-voice", std::format("elevenlabs remix http={} network={}", code, int(reply->error())));
            elevenStatus_ = tr("生成新口音失败（HTTP %1）").arg(code);
            remixId_ = -1;
        } else {
            elevenStatus_ = tr("已为 %1 生成 %2 个版本：试听后选择一个").arg(who).arg(remixVersions_.size());
        }
        emit remixChanged();
        emit changed();
    });
}

void CharacterVoices::playRemixPreview(int index) {
    if (index < 0 || size_t(index) >= remixVersions_.size()) return;
    player_->cancel();
    if (remixPlaying_ == index) {
        remixPlaying_ = -1;
        emit remixChanged();
        return;
    }
    {
        std::lock_guard lock(clipSlot_->mutex);
        clipSlot_->pcm = remixVersions_[size_t(index)].pcm;
    }
    pendingPlayId_ = -1;
    remixPlaying_ = index;
    player_->speak(L"clip");
    emit remixChanged();
}

void CharacterVoices::useRemixPreview(int index) {
    const int row = rowOf(remixId_);
    if (row < 0 || remixBusy_ || index < 0 || size_t(index) >= remixVersions_.size()) return;
    const auto& v = voices_[size_t(row)];
    const auto who = label(v);
    const auto name = (clonePrefix + who + QStringLiteral(" (") + remixAccent_.left(40) + QStringLiteral(")")).left(100);
    QJsonObject body{{"voice_name", name}, {"voice_description", remixAccent_},
                     {"generated_voice_id", remixVersions_[size_t(index)].generatedId}};
    QNetworkRequest request(QUrl(QStringLiteral("https://api.elevenlabs.io/v1/text-to-voice")));
    request.setRawHeader("xi-api-key", QByteArray::fromStdString(elevenKey_));
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setTransferTimeout(60000);
    auto* reply = network_.post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    remixBusy_ = true;
    elevenStatus_ = tr("正在保存 %1 的新声音…").arg(who);
    emit remixChanged();
    emit changed();
    const int id = v.id;
    connect(reply, &QNetworkReply::finished, this, [this, reply, id, who] {
        reply->deleteLater();
        const auto code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto voiceId = QJsonDocument::fromJson(reply->readAll()).object().value(QStringLiteral("voice_id")).toString();
        const int row = rowOf(id);
        if (code != 200 || !validElevenId(voiceId)) {
            log::warn("live-voice", std::format("elevenlabs remix save http={} network={}", code, int(reply->error())));
            elevenStatus_ = tr("保存新声音失败（HTTP %1）").arg(code);
            if (remixId_ == id) remixBusy_ = false;
            emit remixChanged();
            emit changed();
            return;
        }
        if (row >= 0) {
            // The new voice reads the character; an earlier remix stays on the account.
            auto& v = voices_[size_t(row)];
            v.remixedVoice = voiceId;
            v.elevenVoice = voiceId;
            v.autoVoice = false;
            refreshRow(row);
            save();
        }
        elevenStatus_ = tr("%1 现在用新口音的声音朗读").arg(who);
        log::info("live-voice", "elevenlabs remix saved");
        if (remixId_ == id) cancelRemix();
        refreshElevenVoices();
        emit changed();
    });
}

}
