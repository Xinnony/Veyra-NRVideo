// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "AsrModels.h"

#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <windows.h>
#include <algorithm>

namespace veyra::ui {
// The Piper French voice: its on-demand download (pinned sherpa-onnx 1.x
// runtime + voice, SHA-256 verified) and the --tts-worker process that
// synthesizes and plays each line. Started only while it is the active voice.
class PiperVoice final : public QObject {
    Q_OBJECT
public:
    explicit PiperVoice(const QString& dataDirectory, QObject* parent = nullptr);
    ~PiperVoice() override;

    bool installed() const { return assets_.installed(); }
    bool downloading() const { return assets_.downloading(); }
    double progress() const { return double(assets_.received()) / double(std::max<qint64>(1, assets_.totalBytes())); }
    qint64 downloadBytes() const { return assets_.totalBytes(); }
    QString status() const;
    void download();
    void cancelDownload() { assets_.cancel(); }

    // The extra French voices (Jessica, Pierre, Gilles, Tom): one optional download.
    bool voicesInstalled() const { return extras_.installed(); }
    bool voicesDownloading() const { return extras_.downloading(); }
    double voicesProgress() const { return double(extras_.received()) / double(std::max<qint64>(1, extras_.totalBytes())); }
    qint64 voicesBytes() const { return extras_.totalBytes(); }
    QString voicesStatus() const { return extras_.status(); }
    void downloadVoices();
    void cancelVoicesDownload() { extras_.cancel(); }
    // The second pack: Tjiho 1-2.
    bool moreInstalled() const { return more_.installed(); }
    bool moreDownloading() const { return more_.downloading(); }
    double moreProgress() const { return double(more_.received()) / double(std::max<qint64>(1, more_.totalBytes())); }
    qint64 moreBytes() const { return more_.totalBytes(); }
    QString moreStatus() const { return more_.status(); }
    void downloadMore();
    void cancelMoreDownload() { more_.cancel(); }

    // Worker running and its base voice loaded; the extra voice models it has
    // loaded (asr::piperVoiceAssets indexes) and the one loading now (-2: none).
    bool ready() const { return ready_; }
    const QList<int>& loadedModels() const { return loaded_; }
    int loadingModel() const { return loading_; }

    void setActive(bool active);
    // voice: a Piper voice key (see asr::piperVoices), empty for the base voice.
    // interrupt: cut what is still being said. channel, together: see SpeechVoice::speak.
    void speak(const QString& line, const QString& voice = {}, bool interrupt = false,
               const QString& channel = {}, bool together = false);
    void cancel();
    void setVolume(float volume);
    // Evens out the voices' loudness (SpeechVoice::setNormalize in the worker).
    void setNormalize(bool on);

signals:
    void changed();
    void speakingChanged(bool speaking);

private:
    void start();
    void stop();
    void readOutput();
    void send(const QJsonObject& message);

    const QString root_;
    ModelAssets assets_;
    ModelAssets extras_;
    ModelAssets more_;
    QProcess process_;
    HANDLE job_ = nullptr;
    QByteArray lines_;
    QList<QJsonObject> pending_; // lines said before the worker started
    QList<int> loaded_;
    int loading_ = -2;
    QString error_;
    float volume_ = 1.0f;
    bool normalize_ = false;
    bool active_ = false, ready_ = false, failed_ = false, stopping_ = false;
};
}
