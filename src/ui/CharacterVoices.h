// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Per-character voices for live translation. The ASR worker sends a voice
// fingerprint (speaker embedding) per final line. Lines are grouped by voice:
// a line that matches no known voice starts a new detected voice ("Voice 3"),
// which the user can play back and name ("this is Jason"). Each voice can have
// its own Windows or ElevenLabs voice. Named voices stay in the user's data
// folder (live-characters.json, fingerprints only); nothing leaves the PC
// except, with ElevenLabs, the translated text of the line being spoken.
// One exception, chosen by the user: cloning a character's voice on ElevenLabs
// (button, or automatically once enough lines were heard) uploads that
// character's recent clips once. The clips come from audio recognition, or in
// subtitle mode from the programme audio heard while the character's "Name:"
// line was on screen. A named character's clips are also kept on disk
// (live-clone-audio, see CloneAudioStore) until its voice is cloned, so
// closing Veyra loses none; a cloned character records no more, unless a new
// clone is asked for. Veyra never deletes a voice from the ElevenLabs account.
#include "AsrModels.h"
#include "CloneAudioStore.h"

#include <QAbstractListModel>
#include <QElapsedTimer>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace veyra::ui {
namespace elevenlabs { struct Usage; }
class CharacterVoices;
class SpeechVoice;

// The detected voices, for a QML Repeater: rows are inserted and removed one
// by one, so a name being typed in one row survives a new voice appearing.
class VoiceListModel final : public QAbstractListModel {
    Q_OBJECT
public:
    enum Role { Label = Qt::UserRole + 1, Name, Named, Samples, WindowsVoice, ElevenVoice, HasClip, Seconds, Current, Playing, LastLine,
                Gender, GenderSet, Pitch, Rate, Stability, Style, PiperVoice, CloneState, CloneClips, CloneSeconds, Gain,
                RemixedVoice };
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
    // Rows: label, name, named, samples, windowsVoice, elevenVoice, hasClip, seconds, current, playing, lastLine,
    // gender (0 unknown, 1 man, 2 woman: the one in use), genderSet (0 = guessed, else set by the user),
    // pitch, rate, stability, style, gain (the character's voice tuning, see VoiceTune).
    Q_PROPERTY(QAbstractItemModel* voices READ voices CONSTANT)
    // The voice being tried: the character's row (-1 = none) and the voice id
    // ("" = the character's own voice). Play buttons turn into stop buttons.
    Q_PROPERTY(int previewRow READ previewRow NOTIFY previewChanged)
    Q_PROPERTY(QString previewVoiceId READ previewVoiceId NOTIFY previewChanged)
    // Accent change (ElevenLabs Voice Remixing): versions of a character's cloned
    // voice with the accent described, to hear and keep one as a new voice.
    // remixRow: the character (-1 = none); remixPreviews: [{ seconds }].
    Q_PROPERTY(int remixRow READ remixRow NOTIFY remixChanged)
    Q_PROPERTY(bool remixBusy READ remixBusy NOTIFY remixChanged)
    Q_PROPERTY(QVariantList remixPreviews READ remixPreviews NOTIFY remixChanged)
    Q_PROPERTY(int remixPlaying READ remixPlaying NOTIFY remixChanged)
    // The accent asked for by default: a native speaker of the target language.
    Q_PROPERTY(QString defaultAccent READ defaultAccent NOTIFY changed)
    Q_PROPERTY(int voiceCount READ voiceCount NOTIFY voicesChanged)
    Q_PROPERTY(int unnamedCount READ unnamedCount NOTIFY voicesChanged)
    // Last line heard: its voice label ("" = none) and similarity 0..1.
    Q_PROPERTY(QString lastSpeaker READ lastSpeaker NOTIFY speakerChanged)
    Q_PROPERTY(double lastScore READ lastScore NOTIFY speakerChanged)
    Q_PROPERTY(bool lastNew READ lastNew NOTIFY speakerChanged)
    Q_PROPERTY(bool lastLineAvailable READ lastLineAvailable NOTIFY speakerChanged)
    // Similarity a line needs to be given to a voice (percent).
    Q_PROPERTY(int threshold READ threshold WRITE setThreshold NOTIFY changed)
    // [{id, label, gender, languages}]: every installed voice ("" = default first).
    Q_PROPERTY(QVariantList windowsVoices READ windowsVoices NOTIFY changed)
    Q_PROPERTY(bool elevenKeySaved READ elevenKeySaved NOTIFY changed)
    Q_PROPERTY(QVariantList elevenVoices READ elevenVoices NOTIFY changed)
    // [{id, label, gender, languages}]: the installed Piper voices ("" = default first).
    Q_PROPERTY(QVariantList piperVoices READ piperVoices NOTIFY changed)
    Q_PROPERTY(QString elevenDefaultVoice READ elevenDefaultVoice WRITE setElevenDefaultVoice NOTIFY changed)
    Q_PROPERTY(QString elevenStatus READ elevenStatus NOTIFY changed)
    // ElevenLabs usage, for the card on the voice page: the account's credits
    // this billing period (read from its subscription at start, after lines were
    // read, and on refresh) and what Veyra used of them. Keys: known, busy,
    // error ("" = none), used, limit, left, fraction (used / limit, -1 = not
    // known), session (credits since Veyra started, -1 = not known), sent
    // (characters it had read), reset (date, "" = none), tier, invoice ("" = none).
    Q_PROPERTY(QVariantMap elevenUsage READ elevenUsage NOTIFY usageChanged)
    // New characters get a voice of their gender that no other character uses yet
    // (Windows: also the same voice lower or higher). A voice picked by hand stays.
    Q_PROPERTY(bool autoVoices READ autoVoices WRITE setAutoVoices NOTIFY changed)
    // ElevenLabs voice cloning: a named character heard in cloneAfter usable lines
    // and cloneSeconds of audio gets its own cloned voice. Off by default: it
    // uploads the character's clips (audio recognition, or subtitle mode's recorder).
    Q_PROPERTY(bool autoClone READ autoClone WRITE setAutoClone NOTIFY changed)
    Q_PROPERTY(int cloneAfter READ cloneAfter WRITE setCloneAfter NOTIFY changed)
    Q_PROPERTY(int cloneSeconds READ cloneSeconds WRITE setCloneSeconds NOTIFY changed)
    // Most audio kept per character for a clone (seconds).
    Q_PROPERTY(int maxCloneSeconds READ maxCloneSeconds CONSTANT)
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
    // Plays the voice's latest clip; again on the playing row stops it. A voice
    // known only from subtitles has no clip: its last line is read again instead.
    Q_INVOKABLE void playVoice(int row);
    Q_INVOKABLE void removeVoice(int row);
    // Forgets every voice that has no name (noise, music, extras).
    Q_INVOKABLE void clearUnnamed();
    Q_INVOKABLE void setWindowsVoice(int row, const QString& id);
    Q_INVOKABLE void setElevenVoice(int row, const QString& id);
    Q_INVOKABLE void setPiperVoice(int row, const QString& id);
    QVariantList piperVoices() const { return piperVoices_; }
    // Which Piper voices can be used: the base one, and the extra ones once downloaded.
    void setPiperVoices(bool baseInstalled, bool extrasInstalled, bool moreInstalled = false);
    // 0 = guess it, 1 = man, 2 = woman.
    Q_INVOKABLE void setGender(int row, int gender);
    // Tunes a character's voice (see VoiceTune; stability/style below 0 = the voice's own).
    Q_INVOKABLE void setTune(int row, double pitch, double rate, double stability, double style);
    // The character's loudness, 0..5 (500 %); 1 = as synthesized.
    Q_INVOKABLE void setGain(int row, double gain);
    // Reads the character's last line (or a sample sentence) with its tuned speech voice.
    Q_INVOKABLE void previewVoice(int row);
    // The same with another voice id of the engine in use (trying voices in the list).
    Q_INVOKABLE void previewVoiceAs(int row, const QString& voiceId);
    // A voice of the list on its own, without a character (default voice
    // picker): previewRow stays -1 and previewVoiceId is that voice. Again = stop.
    Q_INVOKABLE void previewListVoice(const QString& voiceId);
    // Stops the voice being tried.
    Q_INVOKABLE void stopPreview();
    int previewRow() const { return rowOf(previewId_); }
    QString previewVoiceId() const { return previewVoice_; }
    // The speech voice started or stopped: a preview ends when its voice stops.
    void voiceSpeaking(bool speaking);
    bool autoVoices() const { return autoVoices_; }
    void setAutoVoices(bool value);
    // Clone states of a row (CloneState role).
    // CloneRecollecting: cloned, and gathering audio for a better clone.
    enum CloneStatus { CloneNone = 0, CloneCollecting, CloneUploading, CloneDone, CloneFailed, CloneRecollecting };
    bool autoClone() const { return autoClone_; }
    void setAutoClone(bool value);
    int cloneAfter() const { return cloneAfter_; }
    void setCloneAfter(int value);
    int cloneSeconds() const { return cloneSeconds_; }
    void setCloneSeconds(int value);
    static int maxCloneSeconds();
    // Clones the character's voice now with the clips heard so far (named voices only).
    Q_INVOKABLE void cloneVoice(int row);
    // Cloned character: gathers cloneSeconds of audio again and makes a new
    // clone from it ("Veyra · Jason 2"), which then reads the character; the
    // old one stays on the account. Again on the same row cancels it.
    Q_INVOKABLE void recloneVoice(int row);
    // Makes versions of the character's cloned voice with this accent (a few credits).
    Q_INVOKABLE void remixAccent(int row, const QString& accent);
    // Plays a version; the one playing again stops it.
    Q_INVOKABLE void playRemixPreview(int index);
    // Keeps that version as a new voice and reads the character with it.
    Q_INVOKABLE void useRemixPreview(int index);
    Q_INVOKABLE void cancelRemix();
    int remixRow() const { return rowOf(remixId_); }
    bool remixBusy() const { return remixBusy_; }
    QVariantList remixPreviews() const;
    int remixPlaying() const { return remixPlaying_; }
    QString defaultAccent() const;
    // Subtitle mode: the programme audio while a line of this name was on screen.
    void heardClip(const QString& name, const std::vector<float>& clip);
    // Audio is worth keeping: automatic cloning may still clone someone (or one
    // still to come), or a new clone was asked for.
    bool wantsCloneAudio() const;

    QVariantList windowsVoices() const { return windowsVoices_; }
    void setLanguage(const QString& language);

    bool elevenKeySaved() const { return !elevenKey_.empty(); }
    const std::string& elevenKey() const { return elevenKey_; }
    Q_INVOKABLE bool saveElevenKey(const QString& key);
    Q_INVOKABLE void forgetElevenKey();
    Q_INVOKABLE void refreshElevenVoices();
    // [{id, label, gender, languages, locale, clone}]. Veyra's own voices (clone:
    // cloned from a character, or its accent remix) have no gender on the
    // service: they are given their character's.
    QVariantList elevenVoices() const;
    QString elevenDefaultVoice() const { return elevenDefault_; }
    void setElevenDefaultVoice(const QString& id);
    QString elevenStatus() const { return elevenStatus_; }
    QString elevenVoiceName(const QString& id) const;
    Q_INVOKABLE void refreshElevenUsage();
    QVariantMap elevenUsage() const;
    // Handed to the ElevenLabs voices: what they read is counted there.
    const std::shared_ptr<elevenlabs::Usage>& elevenSent() const { return elevenSent_; }

    // A game subtitle split by speaker: "Jason: Move! Lucia: Go." gives two
    // parts. Text before any name (or with none) has an empty speaker.
    // from/to: where the part (its name tag included) is in subtitle.simplified();
    // textFrom: where its text starts there.
    struct SpokenPart { QString speaker, text; qsizetype from = 0, to = 0, textFrom = 0; };
    // known: a known character's name. "Name:" in the middle of a line (two
    // subtitles read as one, the first without its final mark) is a name when
    // known, or when written in capitals before a capitalised word.
    static std::vector<SpokenPart> splitSpeakers(const QString& subtitle,
                                                 const std::function<bool(const QString&)>& known = {});
    // As splitSpeakers, and a line that starts with the name of a known
    // character without the colon (the OCR missed it) is theirs too.
    std::vector<SpokenPart> splitKnownSpeakers(const QString& subtitle) const;
    // The name of a known character ("JASON", "jason", "Jason.").
    bool isName(const QString& text) const { return voiceNamed(text) != nullptr; }
    // From game subtitles: the line was said by this name. Finds or adds the
    // named voice (no fingerprint) and makes it the current speaker.
    // newText: the part of the line not seen before (a line that grows), for the
    // gender clues; empty = all of it.
    void heardName(const QString& name, const QString& line, const QString& newText = {});
    // Voice keys of the voice with this name; empty = default voice.
    QString windowsVoiceNamed(const QString& name) const;
    QString elevenVoiceNamed(const QString& name) const;
    QString piperVoiceNamed(const QString& name) const;
    // From the recognizer: one final line's fingerprint and audio (16 kHz mono).
    void addLine(qint64 beginUs, qint64 endUs, std::vector<float> embedding, const std::vector<float>& clip);
    // Voice keys for a line that ended at endUs (-1: the latest line). Empty = default voice.
    QString windowsVoiceFor(qint64 endUs) const;
    QString elevenVoiceFor(qint64 endUs) const;
    QString piperVoiceFor(qint64 endUs) const;
    void clearLines();

signals:
    void changed();
    void voicesChanged();
    void speakerChanged();
    // The ElevenLabs key or default voice changed: the voice engine must be rebuilt.
    void elevenChanged();
    // Read this line with these voice keys (play button of a subtitle voice).
    void previewRequested(const QString& text, const QString& windowsVoice, const QString& elevenVoice, const QString& piperVoice);
    void previewChanged();
    void remixChanged();
    void usageChanged();
    // Silence the speech voices now (a preview was stopped).
    void stopSpeechRequested();

private:
    friend class VoiceListModel;
    struct CloneClip {
        std::vector<int16_t> pcm; // 16 kHz mono
        QString file;             // its copy on disk; "" while the voice has no name
    };
    struct Voice {
        int id = 0;
        QString name;                 // empty: detected, not named yet
        int number = 0;               // "Voice N" while unnamed
        std::vector<float> embedding; // unit length, running mean of the samples
        int samples = 0;
        QString windowsVoice, elevenVoice, piperVoice;
        std::vector<int16_t> clip;    // latest usable line, 16 kHz mono, memory only
        QString lastLine;             // latest subtitle line, memory only
        uint64_t lastHeard = 0;
        int genderSet = 0;            // set by the user; 0 = guessed
        double male = 0, female = 0;  // evidence from lines and pitch (the name adds its own)
        bool autoVoice = true;        // the voices were picked automatically
        int assignedFor = -1;         // the gender they were picked for
        double pitch = 1.0, rate = 1.0, stability = -1.0, style = -1.0, gain = 1.0; // VoiceTune
        QString clonedVoice;          // ElevenLabs voice_id cloned from this character
        QString remixedVoice;         // ElevenLabs voice_id remixed from the clone (another accent)
        std::deque<CloneClip> cloneClips; // recent usable lines, bounded (also on disk once named)
        size_t cloneSamples = 0;      // total samples in cloneClips
        bool cloning = false, cloneFailed = false, reclone = false;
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
    const Voice* voiceNamed(const QString& name) const;
    void refreshRow(int row);
    void eraseRow(int row);
    void setPlaying(int id);
    int genderOf(const Voice& voice) const;
    void previewOf(const Voice& voice, const QString& voiceId = {});
    void endPreview();
    // Picks voices for an automatic character when it has none or its gender changed.
    bool assignVoices(Voice& voice);
    void assignAll();
    // The voice id and the pitch that sets it apart from the others.
    std::pair<QString, double> pickWindowsVoice(int gender, int forId) const;
    // The keys handed to the speech engines: voice id plus the character's tuning.
    QString windowsKey(const Voice& voice) const;
    QString elevenKey(const Voice& voice) const;
    QString piperKey(const Voice& voice) const;
    QString pickPiperVoice(int gender, int forId, double pitch) const;
    QString pickElevenVoice(int gender, int forId) const;
    // Clones keep the account's earlier ones: "Veyra · Jason", then "Veyra · Jason 2".
    QString cloneName(const QString& name) const;
    // Clone clips on disk: a named voice's clips not written yet; the oldest past
    // the per-character bound; clips the store let go; files moved to a new name.
    void storeClips(Voice& voice);
    void trimCloneClips(Voice& voice);
    void dropEvicted(const QStringList& files);
    static void relinkClips(Voice& voice, const std::vector<std::pair<QString, QString>>& moved);
    void clearCloneClips(Voice& voice);
    bool isCloneId(const QString& elevenId) const;
    int cloneStateOf(const Voice& voice) const;
    void keepCloneClip(Voice& voice, const std::vector<float>& clip);
    // Starts an automatic clone when the character is ready for one.
    void maybeClone(Voice& voice);
    void startClone(Voice& voice);

    const QString file_;
    CloneAudioStore cloneAudio_;
    ModelAssets assets_;
    QNetworkAccessManager network_;
    VoiceListModel model_{*this};
    std::vector<Voice> voices_;
    std::deque<Line> lines_;
    QVariantList windowsVoices_, elevenVoices_, piperVoices_;
    struct WindowsChoice { QString id; int gender = 0; };
    std::vector<WindowsChoice> windowsChoices_; // installed voices of the language
    std::vector<WindowsChoice> piperChoices_;   // installed Piper voices
    QString windowsDefault_;                    // the language's default voice id
    QString language_;                          // target language (sample sentences)
    bool autoVoices_ = true, autoClone_ = false;
    int cloneAfter_ = 20, cloneSeconds_ = 120;
    QString lastSpeaker_, elevenDefault_, elevenStatus_;
    std::string elevenKey_;
    // Usage: the subscription as last read, and when to read it again.
    struct ElevenUsage {
        bool known = false, busy = false;
        qint64 used = 0, limit = 0, resetAt = 0;    // credits; reset: Unix seconds (0 = none)
        qint64 first = -1, carried = 0;             // credits at the first read; used in past billing periods
        QString tier, invoice, error;
        int64_t seenCharacters = 0, readCharacters = -1; // at the last tick; at the last read
        qint64 changedAt = 0, readAt = 0;           // ms on clock
        int generation = 0;                         // a reply for a key replaced meanwhile is dropped
    } usage_;
    std::shared_ptr<elevenlabs::Usage> elevenSent_;
    QElapsedTimer usageClock_;
    QTimer usageTick_;
    void usageTick();
    void stopUsage();
    double lastScore_ = 0.0;
    int threshold_ = 50;
    int nextId_ = 1, nextNumber_ = 1, currentId_ = -1, playingId_ = -1, pendingPlayId_ = -1;
    static constexpr int kListPreview = -2; // previewId_ of a voice tried without a character
    int previewId_ = -1;           // character whose voice is being tried (-1 = none)
    QString previewVoice_;         // the voice tried ("" = its own)
    bool previewStarted_ = false;  // its audio has started playing
    QTimer previewGuard_;          // a preview that never plays (synthesis failed) ends anyway
    struct RemixVersion {
        QString generatedId;          // ElevenLabs generated_voice_id
        double seconds = 0;
        std::vector<int16_t> pcm;     // 16 kHz mono, memory only
    };
    int remixId_ = -1;                // character being remixed
    bool remixBusy_ = false;
    QString remixAccent_;
    std::vector<RemixVersion> remixVersions_;
    int remixPlaying_ = -1;
    uint64_t heardCounter_ = 0;
    bool enabled_ = false, lastNew_ = false;
    std::shared_ptr<ClipSlot> clipSlot_;
    std::unique_ptr<SpeechVoice> player_; // last: stopped first
};
}
