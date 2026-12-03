// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// Background recording of the programme audio for voice cloning in subtitle
// mode: no speech recognition, only the last seconds of the sound Veyra plays
// (16 kHz mono, memory only), so the audio heard while a "Name:" subtitle was
// on screen can be handed to that character. Runs only while it is switched on.
#include "AsrAudioTap.h"

#include <QObject>
#include <QTimer>
#include <deque>
#include <memory>
#include <vector>

namespace veyra::ui {
class VoiceRecorder final : public QObject {
public:
    explicit VoiceRecorder(QObject* parent = nullptr);
    ~VoiceRecorder() override;
    void setActive(bool active);
    bool active() const { return tap_ != nullptr; }
    // The clock audio is stamped with (steady clock, microseconds).
    static qint64 nowUs();
    // The audio played between the two times, quiet edges trimmed; empty when
    // it was not kept (too old, nothing playing, recorder off).
    std::vector<float> clip(qint64 beginUs, qint64 endUs);

private:
    void drain();
    struct Chunk { qint64 playoutUs = 0; std::vector<float> pcm; };
    std::shared_ptr<asr::AudioTap> tap_;
    asr::Resampler resampler_;
    std::deque<Chunk> heard_;
    size_t heardSamples_ = 0;
    std::vector<float> samples_;
    const void* renderer_ = nullptr;
    sink::AudioFormat format_;
    qint64 lastEndUs_ = 0;
    QTimer timer_;
};
}
