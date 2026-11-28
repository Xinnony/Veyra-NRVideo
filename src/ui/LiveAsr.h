// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "AsrAudioTap.h"
#include "AsrModels.h"
#include "LiveSentences.h"

#include <QElapsedTimer>
#include <QTimer>
#include <deque>

namespace veyra::ui {
class LiveAsr final : public QObject {
    Q_OBJECT
public:
    explicit LiveAsr(const QString& directory);
    ~LiveAsr() override;
    void configure(int model, const QString& language, int threads, int requestedThreads = 0);
    void setEnabled(bool enabled);
    void setPlayback(bool active, bool discontinuity);
    QString status() const;
    int threads() const { return threads_; }
    double realTimeFactor() const { return realTimeFactor_; }
    bool installed() const { return assets_.installed() || legacyRuntimeReady_; }
    bool runtimeUpdateAvailable() const { return legacyRuntimeReady_; }
    bool downloading() const { return assets_.downloading(); }
    qint64 downloadBytes() const { return assets_.totalBytes(); }
    const QString& directory() const { return root_; }
    QString installLayout() const;
    double progress() const { return double(assets_.received()) / double(assets_.totalBytes()); }
    void download();
    void cancel() { assets_.cancel(); }
    void removeModel();
    // Ask the worker for a speaker embedding per final line (restarts it).
    void setSpeakers(bool enabled);

signals:
    void changed();
    void finalText(QString text, QString language, qint64 playoutEndUs,
                   const std::vector<SpeechMark>& marks, bool early);
    void draftText(const QString& text);
    // Voice fingerprint of one final line, [beginUs, endUs] on the playout clock,
    // with that line's audio (16 kHz mono, at most a few seconds) for replay.
    void speakerEmbedding(qint64 beginUs, qint64 endUs, const std::vector<float>& embedding,
                          const std::vector<float>& clip);
    void audioDiscontinuity();

private:
    void tick();
    void refreshLegacyRuntime();
    void start();
    void stop();
    void readOutput();
    void detachTap();
    void attachTap();
    void resetStream();
    bool sendStreamMarker();
    void fail(const QString& reason);
    void setStatus(QString value);
    void summarize(qint64 now);
    void remember(qint64 playoutUs, const std::vector<float>& pcm);
    std::vector<float> clip(qint64 beginUs, qint64 endUs) const;

    const QString root_;
    int model_ = asr::Parakeet;
    QString language_;
    int threads_ = 1, requestedThreads_ = 0;
    LiveSpeechText speechText_;
    ModelAssets assets_;
    bool legacyRuntimeReady_ = false;
    QProcess process_;
    HANDLE job_ = nullptr;
    QTimer timer_;
    QElapsedTimer clock_;
    QString status_;
    QByteArray lines_;
    bool enabled_ = false, active_ = false, ready_ = false, failed_ = false, stopping_ = false, speakers_ = false;
    qint64 startedAt_ = 0, lastAudioAt_ = 0, lastSummaryAt_ = 0, nextAssetCheckAt_ = 0;
    qint64 lastAudioEndUs_ = 0;
    uint64_t epoch_ = 1, sentEpoch_ = 0;
    uint32_t inFlightBytes_ = 0, peakInFlightBytes_ = 0;
    bool gapPending_ = false;
    const void* renderer_ = nullptr;
    sink::AudioFormat format_;
    std::shared_ptr<asr::AudioTap> tap_;
    asr::Resampler resampler_;
    std::vector<float> samples_;
    // Recent recognizer input (only while fingerprints are wanted), so a
    // detected voice can be played back to the user.
    struct HeardAudio { qint64 playoutUs = 0; std::vector<float> pcm; };
    std::deque<HeardAudio> heard_;
    size_t heardSamples_ = 0;
    std::vector<qint64> decodeTimes_;
    std::vector<qint64> endToResults_;
    unsigned bufferDrops_ = 0, emptyResults_ = 0, staleResults_ = 0;
    unsigned stalePcm_ = 0, skippedSegments_ = 0;
    unsigned partials_ = 0;
    qint64 audioMs_ = 0, partialDecodeMs_ = 0;
    qint64 workerCpuMs_ = 0, previousWorkerCpuMs_ = 0;
    double realTimeFactor_ = 0.0;
};
}
