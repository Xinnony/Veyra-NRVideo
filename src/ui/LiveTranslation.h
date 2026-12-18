// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "CaptionPresenter.h"
#include "CharacterVoices.h"
#include "LiveAsr.h"
#include "LiveSentences.h"
#include "PiperVoice.h"
#include "ScreenLineMemory.h"
#include "SpeechVoice.h"
#include "VoiceRecorder.h"
#include <QCache>
#include <QElapsedTimer>
#include <QQueue>
#include <QRectF>
#include <QSettings>
#include <QStringList>
#include <QTimer>
#include <deque>
#include <memory>
#include <optional>

namespace veyra::ui {
class LiveTranslation final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool supported READ sourceSupported NOTIFY changed)
    Q_PROPERTY(bool screenTextSupported READ screenTextSupported CONSTANT)
    Q_PROPERTY(int screenRegion READ screenRegion WRITE setScreenRegion NOTIFY changed)
    // The area read now, whichever region is chosen (fractions of the picture).
    Q_PROPERTY(QRectF screenRect READ screenTextRect NOTIFY changed)
    Q_PROPERTY(QRectF customRegion READ customRegion WRITE setCustomRegion NOTIFY changed)
    Q_PROPERTY(QString screenReading READ screenReading NOTIFY previewChanged)
    Q_PROPERTY(int screenWords READ screenWords NOTIFY previewChanged)
    Q_PROPERTY(bool useGpu READ useGpu WRITE setUseGpu NOTIFY changed)
    Q_PROPERTY(bool windowsCaptionsSupported READ windowsCaptionsSupported CONSTANT)
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY changed)
    Q_PROPERTY(int provider READ provider WRITE setProvider NOTIFY changed)
    Q_PROPERTY(int recognitionSource READ recognitionSource WRITE setRecognitionSource NOTIFY changed)
    Q_PROPERTY(int recognitionModel READ recognitionModel WRITE setRecognitionModel NOTIFY changed)
    Q_PROPERTY(int recognitionThreads READ recognitionThreads WRITE setRecognitionThreads NOTIFY changed)
    Q_PROPERTY(int recognitionEffectiveThreads READ recognitionEffectiveThreads NOTIFY changed)
    Q_PROPERTY(QString recognitionStatus READ recognitionStatus NOTIFY changed)
    Q_PROPERTY(QString recognitionDirectory READ recognitionDirectory CONSTANT)
    Q_PROPERTY(QString recognitionInstallLayout READ recognitionInstallLayout NOTIFY changed)
    Q_PROPERTY(bool recognitionInstalled READ recognitionInstalled NOTIFY changed)
    Q_PROPERTY(bool recognitionRuntimeUpdateAvailable READ recognitionRuntimeUpdateAvailable NOTIFY changed)
    Q_PROPERTY(bool recognitionDownloading READ recognitionDownloading NOTIFY changed)
    Q_PROPERTY(double recognitionProgress READ recognitionProgress NOTIFY changed)
    Q_PROPERTY(qint64 recognitionBytes READ recognitionBytes NOTIFY changed)
    Q_PROPERTY(double recognitionRtf READ recognitionRtf NOTIFY changed)
    Q_PROPERTY(double averageTranslationMs READ averageTranslationMs NOTIFY changed)
    Q_PROPERTY(int skippedSentences READ skippedSentences NOTIFY changed)
    Q_PROPERTY(QString sourceLanguage READ sourceLanguage WRITE setSourceLanguage NOTIFY changed)
    Q_PROPERTY(QString targetLanguage READ targetLanguage WRITE setTargetLanguage NOTIFY changed)
    Q_PROPERTY(bool showOriginal READ showOriginal WRITE setShowOriginal NOTIFY changed)
    // Translates the sentence still being spoken (local model only) as a preview.
    Q_PROPERTY(bool translateDraft READ translateDraft WRITE setTranslateDraft NOTIFY changed)
    // On-screen text already in the target language (the game's own translated
    // subtitles): no translation, no overlay, each line is only read aloud, with
    // the character voice of the "Name:" in front of it.
    Q_PROPERTY(bool voiceOnly READ voiceOnly WRITE setVoiceOnly NOTIFY changed)
    // Voice-only: "Jason: Move!" is read "Jason, Move!" instead of "Move!".
    Q_PROPERTY(bool readNames READ readNames WRITE setReadNames NOTIFY changed)
    // Reads each translated line aloud with a Windows voice of the target language.
    Q_PROPERTY(bool voiceEnabled READ voiceEnabled WRITE setVoiceEnabled NOTIFY changed)
    Q_PROPERTY(int voiceVolume READ voiceVolume WRITE setVoiceVolume NOTIFY changed)
    // Brings every voice to about the same loudness (on by default).
    Q_PROPERTY(bool voiceNormalize READ voiceNormalize WRITE setVoiceNormalize NOTIFY changed)
    // Programme volume (percent) while the voice speaks.
    Q_PROPERTY(int voiceDuck READ voiceDuck WRITE setVoiceDuck NOTIFY changed)
    Q_PROPERTY(QString voiceName READ voiceName NOTIFY changed)
    // 0 = Windows voice, 1 = Piper (natural, French only, downloaded on demand),
    // 2 = ElevenLabs (online, the user's API key; only translated text is sent).
    Q_PROPERTY(int voiceEngine READ voiceEngine WRITE setVoiceEngine NOTIFY changed)
    Q_PROPERTY(bool piperInstalled READ piperInstalled NOTIFY changed)
    Q_PROPERTY(bool piperDownloading READ piperDownloading NOTIFY changed)
    Q_PROPERTY(double piperProgress READ piperProgress NOTIFY changed)
    Q_PROPERTY(qint64 piperBytes READ piperBytes NOTIFY changed)
    Q_PROPERTY(QString piperStatus READ piperStatus NOTIFY changed)
    // The extra Piper voices (Jessica, Pierre, Gilles, Tom), one optional download.
    Q_PROPERTY(bool piperVoicesInstalled READ piperVoicesInstalled NOTIFY changed)
    Q_PROPERTY(bool piperVoicesDownloading READ piperVoicesDownloading NOTIFY changed)
    Q_PROPERTY(double piperVoicesProgress READ piperVoicesProgress NOTIFY changed)
    Q_PROPERTY(qint64 piperVoicesBytes READ piperVoicesBytes NOTIFY changed)
    Q_PROPERTY(QString piperVoicesStatus READ piperVoicesStatus NOTIFY changed)
    // The second Piper pack: Tjiho 1-2.
    Q_PROPERTY(bool piperMoreInstalled READ piperMoreInstalled NOTIFY changed)
    Q_PROPERTY(bool piperMoreDownloading READ piperMoreDownloading NOTIFY changed)
    Q_PROPERTY(double piperMoreProgress READ piperMoreProgress NOTIFY changed)
    Q_PROPERTY(qint64 piperMoreBytes READ piperMoreBytes NOTIFY changed)
    Q_PROPERTY(QString piperMoreStatus READ piperMoreStatus NOTIFY changed)
    // A new subtitle line cuts what the voice is still saying (screen text only).
    Q_PROPERTY(bool voiceInterrupt READ voiceInterrupt WRITE setVoiceInterrupt NOTIFY changed)
    // Piper worker state for the voice lists: base voice ready, the extra voice
    // models loaded (piperVoiceAssets indexes) and the one loading (-2: none).
    Q_PROPERTY(bool piperReady READ piperReady NOTIFY changed)
    Q_PROPERTY(QVariantList piperLoaded READ piperLoaded NOTIFY changed)
    Q_PROPERTY(int piperLoading READ piperLoading NOTIFY changed)
    // Per-character voices (speaker recognition, character list, ElevenLabs key).
    Q_PROPERTY(QObject* characters READ characterVoices CONSTANT)
    Q_PROPERTY(QString apiBase READ apiBase WRITE setApiBase NOTIFY changed)
    Q_PROPERTY(QString apiModel READ apiModel WRITE setApiModel NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString caption READ caption NOTIFY captionChanged)
    Q_PROPERTY(QString translated READ translated NOTIFY captionChanged)
    Q_PROPERTY(bool modelInstalled READ modelInstalled NOTIFY changed)
    Q_PROPERTY(bool downloading READ downloading NOTIFY changed)
    Q_PROPERTY(double downloadProgress READ downloadProgress NOTIFY changed)
    Q_PROPERTY(qint64 downloadBytes READ downloadBytes CONSTANT)
public:
    enum Provider { Local, OpenAi, MyMemory };
    enum Source { VeyraAudio, WindowsCaptions, ScreenText };
    enum ScreenRegion { BottomSubtitles, BottomWide, TopSubtitles, WholePicture, CustomRegion };
    explicit LiveTranslation(const QString& directory, QObject* parent = nullptr);
    ~LiveTranslation() override;
    bool sourceSupported() const;
    static bool screenTextSupported();
    bool screenTextWanted() const { return enabled_ && recognitionSource_ == ScreenText; }
    int screenRegion() const { return screenRegion_; }
    QRectF customRegion() const { return customRegion_; }
    QRectF screenTextRect() const;
    bool screenTextCentered() const;
    QString screenTextLanguage() const;
    int screenTextIntervalMs() const;
    QString screenReading() const { return screenReading_; }
    int screenWords() const { return screenWords_; }
    bool useGpu() const { return useGpu_; }
    static bool windowsCaptionsSupported();
    bool enabled() const { return enabled_; }
    int provider() const { return provider_; }
    int recognitionSource() const { return recognitionSource_; }
    int recognitionModel() const { return recognitionModel_; }
    int recognitionThreads() const { return recognitionThreads_; }
    int recognitionEffectiveThreads() const { return asr_.threads(); }
    QString recognitionStatus() const { return asr_.status(); }
    QString recognitionDirectory() const { return asr_.directory(); }
    QString recognitionInstallLayout() const { return asr_.installLayout(); }
    bool recognitionInstalled() const { return asr_.installed(); }
    bool recognitionRuntimeUpdateAvailable() const { return asr_.runtimeUpdateAvailable(); }
    bool recognitionDownloading() const { return asr_.downloading(); }
    double recognitionProgress() const { return asr_.progress(); }
    qint64 recognitionBytes() const { return asr_.downloadBytes(); }
    double recognitionRtf() const { return asr_.realTimeFactor(); }
    double averageTranslationMs() const { return averageTranslationMs_; }
    int skippedSentences() const { return skippedSentences_; }
    QString sourceLanguage() const;
    QString targetLanguage() const { return targetLanguage_; }
    bool showOriginal() const { return showOriginal_; }
    bool translateDraft() const { return translateDraft_; }
    bool voiceOnly() const { return voiceOnly_; }
    bool readNames() const { return readNames_; }
    bool voiceOnlyActive() const { return voiceOnly_ && recognitionSource_ == ScreenText; }
    bool voiceEnabled() const { return voiceEnabled_; }
    int voiceVolume() const { return voiceVolume_; }
    bool voiceNormalize() const { return voiceNormalize_; }
    int voiceDuck() const { return voiceDuck_; }
    QString voiceName() const { return voiceName_; }
    enum VoiceEngine { WindowsVoice, PiperVoiceEngine, ElevenLabsEngine };
    QObject* characterVoices() { return &characters_; }
    int voiceEngine() const { return voiceEngine_; }
    bool piperInstalled() const { return piper_.installed(); }
    bool piperDownloading() const { return piper_.downloading(); }
    double piperProgress() const { return piper_.progress(); }
    qint64 piperBytes() const { return piper_.downloadBytes(); }
    QString piperStatus() const { return piper_.status(); }
    bool piperVoicesInstalled() const { return piper_.voicesInstalled(); }
    bool piperVoicesDownloading() const { return piper_.voicesDownloading(); }
    double piperVoicesProgress() const { return piper_.voicesProgress(); }
    qint64 piperVoicesBytes() const { return piper_.voicesBytes(); }
    QString piperVoicesStatus() const { return piper_.voicesStatus(); }
    bool piperMoreInstalled() const { return piper_.moreInstalled(); }
    bool piperMoreDownloading() const { return piper_.moreDownloading(); }
    double piperMoreProgress() const { return piper_.moreProgress(); }
    qint64 piperMoreBytes() const { return piper_.moreBytes(); }
    QString piperMoreStatus() const { return piper_.moreStatus(); }
    bool voiceInterrupt() const { return voiceInterrupt_; }
    bool piperReady() const { return piper_.ready(); }
    QVariantList piperLoaded() const {
        QVariantList list;
        for (const int model : piper_.loadedModels()) list << model;
        return list;
    }
    int piperLoading() const { return piper_.loadingModel(); }
    // While the dialog is open: Piper runs and preloads its voices, so trying one is instant.
    Q_INVOKABLE void setVoicesWarm(bool value);
    void setVoiceInterrupt(bool value);
    QString apiBase() const { return apiBase_; }
    QString apiModel() const { return apiModel_; }
    QString status() const;
    struct DisplayCaption {
        QString original;
        QString translated;
        QString draft;
        QString draftTranslated;
    };
    DisplayCaption displayCaption() const;
    QString caption() const { return displayCaption().original; }
    QString translated() const { return displayCaption().translated; }
    bool modelInstalled() const { return assets_.installed(); }
    bool downloading() const { return assets_.downloads.downloading(); }
    double downloadProgress() const { return double(assets_.downloads.received()) / double(downloadBytes()); }
    qint64 downloadBytes() const { return assets_.downloads.totalBytes(); }

    void setEnabled(bool value);
    void setProvider(int value);
    void setRecognitionSource(int value);
    void setScreenRegion(int value);
    void setCustomRegion(QRectF value);
    void setUseGpu(bool value);
    void acceptScreenText(const QString& text, bool ready, const QString& error,
                          const QString& reading = {}, int words = 0);
    void setRecognitionModel(int value);
    void setRecognitionThreads(int value);
    void setSourceLanguage(QString value);
    void setTargetLanguage(QString value);
    void setShowOriginal(bool value);
    void setTranslateDraft(bool value);
    void setVoiceOnly(bool value);
    void setReadNames(bool value);
    void setVoiceEnabled(bool value);
    void setVoiceVolume(int value);
    void setVoiceNormalize(bool on);
    void setVoiceDuck(int value);
    void setVoiceEngine(int value);
    Q_INVOKABLE void downloadPiper() { piper_.download(); }
    Q_INVOKABLE void cancelPiperDownload() { piper_.cancelDownload(); }
    Q_INVOKABLE void downloadPiperVoices() { piper_.downloadVoices(); }
    Q_INVOKABLE void cancelPiperVoicesDownload() { piper_.cancelVoicesDownload(); }
    Q_INVOKABLE void downloadPiperMore() { piper_.downloadMore(); }
    Q_INVOKABLE void cancelPiperMoreDownload() { piper_.cancelMoreDownload(); }
    void setApiBase(QString value);
    void setApiModel(QString value);
    Q_INVOKABLE void setApiKey(const QString& value);
    Q_INVOKABLE void openWindowsCaptions();
    Q_INVOKABLE void downloadModel();
    Q_INVOKABLE void cancelModelDownload();
    Q_INVOKABLE void downloadRecognitionModel();
    Q_INVOKABLE bool openRecognitionDirectory() const;
    Q_INVOKABLE void cancelRecognitionDownload() { asr_.cancel(); }
    Q_INVOKABLE void deleteRecognitionModel();
    void setPlayback(quint64 session, bool active, bool discontinuity);
signals:
    void changed();
    void captionChanged();
    void previewChanged();
    // Gain factor (0..1) for the programme audio while the voice speaks.
    void audioDuckChanged(double factor);
private:
    struct Work {
        quint64 id = 0;
        LiveSentence sentence;
        QStringList context;
        QString cacheKey;
        qint64 screenStart = -1;
        int phrases = 1;
        std::vector<qint64> wordEnds;
    };
    struct Row {
        quint64 id = 0;
        qint64 until = 0;
        qint64 originalUntil = 0;
        QString original;
        QString translated;
    };

    struct SpeechRow {
        Work work;
        QString translated;
        qint64 readyAt = 0;
    };

    void setStatus(QString status);
    void configureAsr();
    void tick();
    void readCaptions();
    void acceptCaption(const QString& text);
    void acceptScreenLine(const QString& text);
    void stepScreenPresenter();
    void tickScreen(qint64 now);
    void serverNotListening(qint64 now);
    bool usingGpu() const { return useGpu_ && !gpuFailed_ && assets_.vulkanInstalled(); }
    QString cacheKey(const QString& language, const QString& text) const;
    void addSentences(std::vector<LiveSentence> sentences);
    void displayTranslation(const Work& work, QString translation);
    void resetCaption();
    void cancelRequest();
    void discardHiddenWork();
    void addSpeech(std::vector<LiveSentence> sentences);
    bool resolveSpeech(const Work& work);
    void queueSpeechResult(const Work& work, QString translation);
    void skipSpeech(const Work& work, bool stale);
    void pruneSpeech(qint64 now);
    void advanceSpeech(qint64 now);
    void startLocal();
    void stopLocal();
    QString inProgressText() const;
    void updateDraftTranslation();
    void requestDraft();
    void cancelDraft(bool clearShown);
    // endUs: playout time the spoken line ended (picks the character voice), -1 if unknown.
    void speakLine(const QString& line, qint64 endUs = -1);
    // One line with these voice keys (empty = default voice).
    // channel, together: see SpeechVoice::speak.
    void speakWith(const QString& line, const QString& windowsVoice, const QString& elevenVoice, const QString& piperVoice,
                   bool preview = false, bool interrupt = false, const QString& channel = {}, bool together = false);
    // Reads a new on-screen line aloud, split by speaker (voice-only mode, or
    // its translation when translated).
    void readScreenLine(const QString& text, bool translated);
    // Voice cloning in subtitle mode: records in the background while it is on,
    // and gives the audio of a "Name:" line to that character when it ends.
    void updateCloneRecorder();
    void finishCloneLine();
    bool useElevenLabs() const;
    void rebuildElevenLabs();
    void setVoiceSpeaking(bool speaking);
    void updateVoiceName();
    bool usePiper() const;
    void updateVoiceEngine();
    void stepDuck();
    void requestTranslation(Work work);
    void receiveTranslation(QNetworkReply* reply, const Work& work);
    void summarize(qint64 now);
    void prune(qint64 now);

    TranslationAssets assets_;
    LiveAsr asr_;
    QSettings settings_;
    QNetworkAccessManager remoteNetwork_, localNetwork_;
    QProcess reader_, server_;
    QTimer timer_, duckTimer_;
    QTimer piperPreview_; // keeps Piper running a minute after a preview
    std::unique_ptr<SpeechVoice> voice_;
    PiperVoice piper_;
    CharacterVoices characters_;
    std::unique_ptr<SpeechVoice> eleven_;
    int voiceEngine_ = WindowsVoice;
    bool voiceEnabled_ = false, voiceSpeaking_ = false;
    int voiceVolume_ = 100, voiceDuck_ = 35;
    bool voiceNormalize_ = true;
    double duck_ = 1.0;
    QString voiceName_;
    QElapsedTimer clock_;
    QNetworkReply* request_ = nullptr;
    HANDLE serverJob_ = nullptr;
    bool enabled_ = false, active_ = false, captionsOpen_ = false, serverFailed_ = false, readerStarted_ = false;
    bool showOriginal_ = true, useGpu_ = true, gpuFailed_ = false;
    int screenRegion_ = BottomSubtitles, screenWords_ = 0, screenRetries_ = 0;
    QRectF customRegion_{0.08, 0.70, 0.84, 0.27};
    QString screenCurrent_, screenReading_, screenError_;
    quint64 screenLine_ = 0, screenSequence_ = 0, screenRequested_ = 0;
    qint64 screenStart_ = 0, screenRetryAt_ = 0;
    CaptionPresenter<DisplayCaption> screenPresenter_;
    int provider_ = Local;
    int recognitionSource_ = VeyraAudio, recognitionModel_ = asr::Parakeet, recognitionThreads_ = 0;
    quint16 serverPort_ = 0;
    quint64 session_ = 0, nextSentence_ = 0, requestSentence_ = 0;
    qint64 requestedAt_ = 0, serverStartedAt_ = 0, lastCaptionReadAt_ = 0, lastSummaryAt_ = 0;
    QByteArray captionBuffer_, serverKey_;
    QString raw_, status_;
    QString sourceLanguage_, targetLanguage_, apiBase_, apiModel_;
    QByteArray apiKey_;
    LiveSentences sentences_;
    QQueue<Work> queue_;
    std::deque<Row> rows_;
    std::deque<SpeechRow> speechReady_;
    std::optional<SpeechRow> speechShown_;
    std::optional<Work> speechRequest_;
    QString speechDraft_;
    // Preview of the sentence in progress: what was sent, what is wanted now, what is shown.
    QNetworkReply* draftRequest_ = nullptr;
    QString draftSource_, draftWanted_, draftTranslated_, draftShownFor_;
    qint64 nextDraftAt_ = 0;
    bool translateDraft_ = true;
    bool voiceOnly_ = false, readNames_ = false, voiceInterrupt_ = false, voicesWarm_ = false;
    ScreenLineMemory screenMemory_; // the on-screen sentences already read aloud
    VoiceRecorder cloneRecorder_;
    QString cloneSpeaker_;   // the one character of the line on screen ("" = none or several)
    qint64 cloneStartUs_ = 0;
    qint64 speechSwapAt_ = 0, speechBurstSwapAt_ = 0, speechHideAt_ = 0, draftHideAt_ = 0;
    QStringList context_;
    QCache<QString, QString> cache_{200};
    std::vector<qint64> requestTimes_, displayDelays_, spokenDelays_;
    int sentenceCount_ = 0, requestedCount_ = 0, cacheHits_ = 0, stale_ = 0, hidden_ = 0, failures_ = 0;
    int skippedSentences_ = 0;
    int draftRequests_ = 0, draftsShown_ = 0;
    int earlySentences_ = 0, displayedSentences_ = 0;
    double averageTranslationMs_ = 0.0;
};
}
