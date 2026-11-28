// SPDX-License-Identifier: GPL-3.0-only
#include "CharacterVoices.h"
#include "ElevenLabsVoice.h"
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

#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QSaveFile>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <functional>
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
    default: return {};
    }
}

QHash<int, QByteArray> VoiceListModel::roleNames() const {
    return {{Label, "label"}, {Name, "name"}, {Named, "named"}, {Samples, "samples"},
            {WindowsVoice, "windowsVoice"}, {ElevenVoice, "elevenVoice"}, {HasClip, "hasClip"},
            {Seconds, "seconds"}, {Current, "current"}, {Playing, "playing"}};
}

// --- voices -----------------------------------------------------------------

CharacterVoices::CharacterVoices(const QString& dataDirectory, QObject* parent)
    : QObject(parent), file_(QDir(dataDirectory).filePath(QStringLiteral("live-characters.json"))),
      assets_(asr::root(dataDirectory), asr::speakerAssets()), clipSlot_(std::make_shared<ClipSlot>()) {
    connect(&assets_, &ModelAssets::changed, this, &CharacterVoices::changed);
    load();
    elevenKey_ = elevenlabs::loadKey();
    if (!elevenKey_.empty()) refreshElevenVoices();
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
            QMetaObject::invokeMethod(this, [this, speaking] { setPlaying(speaking ? pendingPlayId_ : -1); },
                                      Qt::QueuedConnection);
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
    for (const auto& entry : root.value(QStringLiteral("characters")).toArray()) {
        const auto object = entry.toObject();
        Voice v;
        v.id = nextId_++;
        v.name = cleanName(object.value(QStringLiteral("name")).toString());
        v.samples = std::max(1, object.value(QStringLiteral("samples")).toInt(1));
        v.windowsVoice = object.value(QStringLiteral("windowsVoice")).toString().left(512);
        v.elevenVoice = object.value(QStringLiteral("elevenVoice")).toString().left(64);
        for (const auto& value : object.value(QStringLiteral("embedding")).toArray()) v.embedding.push_back(float(value.toDouble()));
        normalize(v.embedding);
        if (!v.name.isEmpty() && !v.embedding.empty() && voices_.size() < size_t(maxVoices))
            voices_.push_back(std::move(v));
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
                                {"elevenVoice", v.elevenVoice}, {"embedding", embedding}});
    }
    QSaveFile file(file_);
    if (!file.open(QIODevice::WriteOnly)) return;
    file.write(QJsonDocument(QJsonObject{{"enabled", enabled_}, {"threshold", threshold_},
        {"elevenDefault", elevenDefault_}, {"characters", list}}).toJson(QJsonDocument::Indented));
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

QString CharacterVoices::windowsVoiceFor(qint64 endUs) const {
    const auto* v = voiceOfLine(endUs);
    return v ? v->windowsVoice : QString{};
}

QString CharacterVoices::elevenVoiceFor(qint64 endUs) const {
    const auto* v = voiceOfLine(endUs);
    return v ? v->elevenVoice : QString{};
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
        if (into.windowsVoice.isEmpty()) into.windowsVoice = from.windowsVoice;
        if (into.elevenVoice.isEmpty()) into.elevenVoice = from.elevenVoice;
        if (from.lastHeard > into.lastHeard || into.clip.empty()) {
            if (!from.clip.empty()) into.clip = from.clip;
            into.lastHeard = std::max(into.lastHeard, from.lastHeard);
        }
        const int intoId = into.id, fromId = from.id;
        for (auto& line : lines_)
            if (line.voice == fromId) line.voice = intoId;
        if (currentId_ == fromId) currentId_ = intoId;
        eraseRow(row);
        refreshRow(rowOf(intoId));
    } else {
        auto& v = voices_[size_t(row)];
        v.name = clean;
        if (clean.isEmpty() && v.number == 0) v.number = nextNumber_++;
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
    refreshRow(row);
    save();
}

void CharacterVoices::setElevenVoice(int row, const QString& id) {
    if (row < 0 || size_t(row) >= voices_.size()) return;
    voices_[size_t(row)].elevenVoice = id.left(64);
    refreshRow(row);
    save();
}

void CharacterVoices::setLanguage(const QString& language) {
    windowsVoices_.clear();
    windowsVoices_ << QVariantMap{{"id", QString{}}, {"label", tr("默认")}};
    for (const auto& v : SpeechVoice::windowsVoices(language.toStdWString()))
        windowsVoices_ << QVariantMap{{"id", QString::fromStdWString(v.id)}, {"label", QString::fromStdWString(v.name)}};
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
    return true;
}

void CharacterVoices::forgetElevenKey() {
    elevenlabs::forgetKey();
    elevenKey_.clear();
    elevenVoices_.clear();
    elevenStatus_.clear();
    emit elevenChanged();
    emit changed();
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
        for (const auto& entry : voices) {
            const auto v = entry.toObject();
            const auto labels = v.value(QStringLiteral("labels")).toObject();
            QStringList traits;
            for (const auto* key : {"gender", "age", "accent"}) {
                const auto t = labels.value(QLatin1String(key)).toString();
                if (!t.isEmpty()) traits << t;
            }
            auto label = v.value(QStringLiteral("name")).toString().left(60);
            if (!traits.isEmpty()) label += QStringLiteral(" · ") + traits.join(QStringLiteral(", "));
            elevenVoices_ << QVariantMap{{"id", v.value(QStringLiteral("voice_id")).toString().left(64)}, {"label", label}};
        }
        if (elevenDefault_.isEmpty() && !elevenVoices_.isEmpty()) {
            elevenDefault_ = elevenVoices_.first().toMap().value(QStringLiteral("id")).toString();
            save();
            emit elevenChanged();
        }
        elevenStatus_ = tr("%1 个 ElevenLabs 语音").arg(elevenVoices_.size());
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
}
