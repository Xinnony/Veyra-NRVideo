// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Per-character voices for live translation. The ASR worker sends a voice
// fingerprint (speaker embedding) per final line. Lines are grouped by voice:
// a line that matches no known voice starts a new detected voice ("Voice 3"),
// which the user can play back and name ("this is Jason"). Each voice can have
// its own Windows or ElevenLabs voice. Named voices stay in the user's data
// folder (live-characters.json, fingerprints only, never audio); nothing leaves
// the PC except, with ElevenLabs, the translated text of the line being spoken.
#include "AsrModels.h"

#include <QAbstractListModel>
#include <QNetworkAccessManager>
#include <QObject>
#include <QVariantList>
#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <vector>

namespace veyra::ui {
class CharacterVoices;
class SpeechVoice;

// The detected voices, for a QML Repeater: rows are inserted and removed one
// by one, so a name being typed in one row survives a new voice appearing.
class VoiceListModel final : public QAbstractListModel {
    Q_OBJECT
public:
    enum Role { Label = Qt::UserRole + 1, Name, Named, Samples, WindowsVoice, ElevenVoice, HasClip, Seconds, Current, Playing };
    explicit VoiceListModel(const CharacterVoices& owner) : owner_(owner) {}
    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

private:
    friend class CharacterVoices;
    const CharacterVoices& owner_;
};

class CharacterVoices final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY changed)
    Q_PROPERTY(bool modelInstalled READ modelInstalled NOTIFY changed)
    Q_PROPERTY(bool modelDownloading READ modelDownloading NOTIFY changed)
    Q_PROPERTY(double modelProgress READ modelProgress NOTIFY changed)
    Q_PROPERTY(qint64 modelBytes READ modelBytes CONSTANT)
    Q_PROPERTY(QString modelStatus READ modelStatus NOTIFY changed)
    // Rows: label, name, named, samples, windowsVoice, elevenVoice, hasClip, seconds, current, playing.
    Q_PROPERTY(QAbstractItemModel* voices READ voices CONSTANT)
    Q_PROPERTY(int voiceCount READ voiceCount NOTIFY voicesChanged)
    Q_PROPERTY(int unnamedCount READ unnamedCount NOTIFY voicesChanged)
    // Last line heard: its voice label ("" = none) and similarity 0..1.
    Q_PROPERTY(QString lastSpeaker READ lastSpeaker NOTIFY speakerChanged)
    Q_PROPERTY(double lastScore READ lastScore NOTIFY speakerChanged)
    Q_PROPERTY(bool lastNew READ lastNew NOTIFY speakerChanged)
    Q_PROPERTY(bool lastLineAvailable READ lastLineAvailable NOTIFY speakerChanged)
    // Similarity a line needs to be given to a voice (percent).
    Q_PROPERTY(int threshold READ threshold WRITE setThreshold NOTIFY changed)
    // [{id, label}] for the target language.
    Q_PROPERTY(QVariantList windowsVoices READ windowsVoices NOTIFY changed)
    Q_PROPERTY(bool elevenKeySaved READ elevenKeySaved NOTIFY changed)
    Q_PROPERTY(QVariantList elevenVoices READ elevenVoices NOTIFY changed)
    Q_PROPERTY(QString elevenDefaultVoice READ elevenDefaultVoice WRITE setElevenDefaultVoice NOTIFY changed)
    Q_PROPERTY(QString elevenStatus READ elevenStatus NOTIFY changed)
public:
    CharacterVoices(const QString& dataDirectory, QObject* parent = nullptr);
    ~CharacterVoices() override;

    bool enabled() const { return enabled_; }
    void setEnabled(bool value);
    // Embeddings are wanted from the recognizer (enabled and the model is installed).
    bool active() const { return enabled_ && assets_.installed(); }
    bool modelInstalled() const { return assets_.installed(); }
    bool modelDownloading() const { return assets_.downloading(); }
    double modelProgress() const { return double(assets_.received()) / double(std::max<qint64>(1, assets_.totalBytes())); }
    qint64 modelBytes() const { return assets_.totalBytes(); }
    QString modelStatus() const { return assets_.status(); }
    Q_INVOKABLE void downloadModel() { assets_.download(); }
    Q_INVOKABLE void cancelModelDownload() { assets_.cancel(); }

    QAbstractItemModel* voices() { return &model_; }
    int voiceCount() const { return int(voices_.size()); }
    int unnamedCount() const;
    QString lastSpeaker() const { return lastSpeaker_; }
    double lastScore() const { return lastScore_; }
    bool lastNew() const { return lastNew_; }
    bool lastLineAvailable() const { return !lines_.empty(); }
    int threshold() const { return threshold_; }
    void setThreshold(int value);
    // Names a voice. Empty makes it a detected voice again (not saved); the name
    // of another voice merges both (one character split in two by the matcher).
    Q_INVOKABLE void renameVoice(int row, const QString& name);
    // Plays the voice's latest clip; again on the playing row stops it.
    Q_INVOKABLE void playVoice(int row);
    Q_INVOKABLE void removeVoice(int row);
    // Forgets every voice that has no name (noise, music, extras).
    Q_INVOKABLE void clearUnnamed();
    Q_INVOKABLE void setWindowsVoice(int row, const QString& id);
    Q_INVOKABLE void setElevenVoice(int row, const QString& id);

    QVariantList windowsVoices() const { return windowsVoices_; }
    void setLanguage(const QString& language);

    bool elevenKeySaved() const { return !elevenKey_.empty(); }
    const std::string& elevenKey() const { return elevenKey_; }
    Q_INVOKABLE bool saveElevenKey(const QString& key);
    Q_INVOKABLE void forgetElevenKey();
    Q_INVOKABLE void refreshElevenVoices();
    QVariantList elevenVoices() const { return elevenVoices_; }
    QString elevenDefaultVoice() const { return elevenDefault_; }
    void setElevenDefaultVoice(const QString& id);
    QString elevenStatus() const { return elevenStatus_; }
    QString elevenVoiceName(const QString& id) const;

    // From the recognizer: one final line's fingerprint and audio (16 kHz mono).
    void addLine(qint64 beginUs, qint64 endUs, std::vector<float> embedding, const std::vector<float>& clip);
    // Voice keys for a line that ended at endUs (-1: the latest line). Empty = default voice.
    QString windowsVoiceFor(qint64 endUs) const;
    QString elevenVoiceFor(qint64 endUs) const;
    void clearLines();

signals:
    void changed();
    void voicesChanged();
    void speakerChanged();
    // The ElevenLabs key or default voice changed: the voice engine must be rebuilt.
    void elevenChanged();

private:
    friend class VoiceListModel;
    struct Voice {
        int id = 0;
        QString name;                 // empty: detected, not named yet
        int number = 0;               // "Voice N" while unnamed
        std::vector<float> embedding; // unit length, running mean of the samples
        int samples = 0;
        QString windowsVoice, elevenVoice;
        std::vector<int16_t> clip;    // latest usable line, 16 kHz mono, memory only
        uint64_t lastHeard = 0;
    };
    struct Line {
        qint64 beginUs = 0, endUs = 0;
        int voice = -1; // Voice::id
    };
    struct ClipSlot;
    void load();
    void save() const;
    QString label(const Voice& voice) const;
    int rowOf(int id) const;
    const Voice* voiceOfLine(qint64 endUs) const;
    void refreshRow(int row);
    void eraseRow(int row);
    void setPlaying(int id);

    const QString file_;
    ModelAssets assets_;
    QNetworkAccessManager network_;
    VoiceListModel model_{*this};
    std::vector<Voice> voices_;
    std::deque<Line> lines_;
    QVariantList windowsVoices_, elevenVoices_;
    QString lastSpeaker_, elevenDefault_, elevenStatus_;
    std::string elevenKey_;
    double lastScore_ = 0.0;
    int threshold_ = 50;
    int nextId_ = 1, nextNumber_ = 1, currentId_ = -1, playingId_ = -1, pendingPlayId_ = -1;
    uint64_t heardCounter_ = 0;
    bool enabled_ = false, lastNew_ = false;
    std::shared_ptr<ClipSlot> clipSlot_;
    std::unique_ptr<SpeechVoice> player_; // last: stopped first
};
}
