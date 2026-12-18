// SPDX-License-Identifier: GPL-3.0-only
#include "PiperVoice.h"
#include "LocalWorkerJob.h"
#include "veyra/Log.h"

#include <QCoreApplication>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <format>
#include <utility>

namespace veyra::ui {

PiperVoice::PiperVoice(const QString& dataDirectory, QObject* parent)
    : QObject(parent), root_(asr::root(dataDirectory)), assets_(root_, asr::piperAssets()),
      extras_(root_, asr::piperVoicePack(0)), more_(root_, asr::piperVoicePack(1)) {
    process_.setStandardErrorFile(QProcess::nullDevice());
    process_.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) {
        args->flags |= CREATE_NO_WINDOW;
    });
    connect(&assets_, &ModelAssets::changed, this, [this] {
        if (!assets_.downloading() && assets_.installed()) {
            failed_ = false;
            if (active_ && process_.state() == QProcess::NotRunning) start();
        }
        emit changed();
    });
    // New voices are found by a fresh worker (it checks the files of a voice once).
    for (auto* pack : {&extras_, &more_}) {
        connect(pack, &ModelAssets::changed, this, [this, pack] {
            if (!pack->downloading() && pack->installed() && process_.state() != QProcess::NotRunning) {
                stop();
                if (active_) start();
            }
            emit changed();
        });
    }
    // An earlier version offered the MLS voices (77 MB), left out since: not
    // intelligible French. Its folder, inside Veyra's own voice cache, goes.
    if (QDir mls(QDir(root_).filePath(QStringLiteral("voices/piper-fr_FR-mls-medium"))); mls.exists()) {
        const bool removed = mls.removeRecursively();
        log::info("live-voice", std::format("removed the MLS voices folder ok={}", removed));
    }
    connect(&process_, &QProcess::started, this, [this] {
        if (!active_ || stopping_) { process_.kill(); return; }
        job_ = attachLocalWorkerJob(DWORD(process_.processId()));
        if (!job_) { stop(); failed_ = true; error_ = QStringLiteral("job"); emit changed(); return; }
        send({{"folder", root_}, {"threads", 2}});
        send({{"volume", double(volume_)}});
        send({{"normalize", normalize_}});
        for (const auto& message : std::exchange(pending_, {})) send(message);
    });
    connect(&process_, &QProcess::readyReadStandardOutput, this, &PiperVoice::readOutput);
    connect(&process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart || !active_) return;
        failed_ = true;
        error_ = QStringLiteral("process-start");
        log::warn("live-voice", "piper worker failed to start");
        emit changed();
    });
    connect(&process_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus) {
        if (job_) CloseHandle(std::exchange(job_, nullptr));
        ready_ = false;
        emit speakingChanged(false);
        if (std::exchange(stopping_, false) || !active_) return;
        failed_ = true;
        if (error_.isEmpty()) error_ = QStringLiteral("exit-%1").arg(code);
        log::warn("live-voice", std::format("piper worker stopped: {}", error_.toStdString()));
        emit changed();
    });
}

PiperVoice::~PiperVoice() {
    process_.disconnect(this);
    active_ = false;
    stop();
    if (process_.state() != QProcess::NotRunning) process_.waitForFinished(1500);
}

QString PiperVoice::status() const {
    if (assets_.downloading() || (!assets_.installed() && !assets_.status().isEmpty())) return assets_.status();
    if (failed_) return tr("Piper 语音无法启动（%1）").arg(error_);
    return {};
}

void PiperVoice::download() {
    if (process_.state() == QProcess::NotRunning) assets_.download();
}

void PiperVoice::downloadVoices() {
    // The extra voices use the base voice's phoneme data: it comes first.
    if (assets_.installed()) extras_.download();
}

void PiperVoice::downloadMore() {
    if (assets_.installed()) more_.download();
}

void PiperVoice::setActive(bool active) {
    if (active_ == active) return;
    active_ = active;
    failed_ = false;
    error_.clear();
    if (active_) {
        assets_.refreshInstalled();
        if (assets_.installed()) start();
    } else {
        stop();
    }
    emit changed();
}

void PiperVoice::start() {
    if (process_.state() != QProcess::NotRunning) return;
    ready_ = false;
    loaded_.clear();
    loading_ = -2;
    stopping_ = false;
    lines_.clear();
    process_.start(QCoreApplication::applicationFilePath(), {QStringLiteral("--tts-worker")});
    log::info("live-voice", "starting piper worker");
}

void PiperVoice::stop() {
    ready_ = false;
    pending_.clear();
    loaded_.clear();
    loading_ = -2;
    if (job_) CloseHandle(std::exchange(job_, nullptr));
    if (process_.state() == QProcess::NotRunning) return;
    stopping_ = true;
    // Closing stdin ends the worker loop; kill as a backstop for a stuck synth.
    process_.closeWriteChannel();
    if (!process_.waitForFinished(300)) process_.kill();
}

void PiperVoice::send(const QJsonObject& message) {
    if (process_.state() != QProcess::Running) return;
    process_.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
}

void PiperVoice::readOutput() {
    lines_ += process_.readAllStandardOutput();
    for (qsizetype end; (end = lines_.indexOf('\n')) >= 0;) {
        const auto message = QJsonDocument::fromJson(lines_.first(end).trimmed()).object();
        lines_.remove(0, end + 1);
        if (message.contains(QStringLiteral("speaking"))) {
            emit speakingChanged(message.value(QStringLiteral("speaking")).toBool());
        } else if (message.contains(QStringLiteral("ready"))) {
            ready_ = true;
            log::info("live-voice", "piper voice ready");
            send({{"preload", true}});
            emit changed();
        } else if (message.contains(QStringLiteral("loading"))) {
            loading_ = message.value(QStringLiteral("loading")).toInt();
            emit changed();
        } else if (message.contains(QStringLiteral("loaded"))) {
            const int model = message.value(QStringLiteral("loaded")).toInt();
            if (message.value(QStringLiteral("ok")).toBool() && !loaded_.contains(model)) loaded_.append(model);
            if (loading_ == model) loading_ = -2;
            emit changed();
        } else if (message.contains(QStringLiteral("preloaded"))) {
            loading_ = -2;
            log::info("live-voice", std::format("piper voices preloaded models={}", loaded_.size()));
            emit changed();
        } else if (message.contains(QStringLiteral("error"))) {
            error_ = message.value(QStringLiteral("error")).toString();
            log::warn("live-voice", std::format("piper worker error={} code={}", error_.toStdString(),
                message.value(QStringLiteral("code")).toInteger()));
        }
    }
}

// Lines sent before the worker is ready wait in the pipe; the worker reads them
// once the model is loaded, and its age limit drops any that went stale.
void PiperVoice::speak(const QString& line, const QString& voice, bool interrupt, const QString& channel, bool together) {
    QJsonObject message{{"speak", line}};
    if (!voice.isEmpty()) message.insert(QStringLiteral("voice"), voice);
    if (interrupt) message.insert(QStringLiteral("interrupt"), true);
    if (!channel.isEmpty()) message.insert(QStringLiteral("channel"), channel);
    if (together) message.insert(QStringLiteral("together"), true);
    if (process_.state() != QProcess::Running) {
        // Starting (a preview just switched Piper on): said once the worker runs.
        if (!active_) return;
        if (interrupt) pending_.clear();
        while (pending_.size() >= 2) pending_.removeFirst();
        pending_.append(message);
        return;
    }
    send(message);
}
void PiperVoice::cancel() { send({{"cancel", true}}); }
void PiperVoice::setNormalize(bool on) {
    normalize_ = on;
    send({{"normalize", on}});
}
void PiperVoice::setVolume(float volume) {
    volume_ = volume;
    send({{"volume", double(volume)}});
}

}
