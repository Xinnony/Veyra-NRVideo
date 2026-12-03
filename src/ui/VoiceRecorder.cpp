// SPDX-License-Identifier: GPL-3.0-only
#include "VoiceRecorder.h"
#include "AsrModels.h"
#include "veyra/Log.h"

#include <algorithm>
#include <cmath>

namespace veyra::ui {
namespace {
constexpr size_t keepSamples = size_t(asr::sampleRate) * 40;
constexpr qint64 maxClipUs = 15000000;

// Drops the quiet start and end (music under a pause, the subtitle staying up
// after the line was said). Frames of 20 ms against a fraction of the loudest.
void trimQuiet(std::vector<float>& pcm) {
    constexpr size_t frame = size_t(asr::sampleRate) / 50;
    const size_t frames = pcm.size() / frame;
    if (frames < 3) return;
    std::vector<float> rms(frames);
    float peak = 0.0f;
    for (size_t f = 0; f < frames; ++f) {
        double sum = 0.0;
        for (size_t i = f * frame; i < (f + 1) * frame; ++i) sum += double(pcm[i]) * pcm[i];
        rms[f] = float(std::sqrt(sum / double(frame)));
        peak = std::max(peak, rms[f]);
    }
    const float floor = std::max(0.004f, peak * 0.12f);
    size_t first = 0, last = frames;
    while (first < frames && rms[first] < floor) ++first;
    while (last > first && rms[last - 1] < floor) --last;
    if (first >= last) { pcm.clear(); return; }
    // A little margin keeps the start and end of words.
    first = first > 5 ? first - 5 : 0;
    last = std::min(frames, last + 5);
    pcm.erase(pcm.begin() + qsizetype(last * frame), pcm.end());
    pcm.erase(pcm.begin(), pcm.begin() + qsizetype(first * frame));
}
}

VoiceRecorder::VoiceRecorder(QObject* parent) : QObject(parent) {
    timer_.setInterval(50);
    connect(&timer_, &QTimer::timeout, this, &VoiceRecorder::drain);
}

VoiceRecorder::~VoiceRecorder() { setActive(false); }

qint64 VoiceRecorder::nowUs() { return sink::recordingClockUs(); }

void VoiceRecorder::setActive(bool active) {
    if (active == (tap_ != nullptr)) return;
    if (active) {
        tap_ = std::make_shared<asr::AudioTap>();
        sink::addRecordingAudioSink(tap_);
        timer_.start();
        log::info("live-voice", "clone recorder attached");
    } else {
        timer_.stop();
        sink::removeRecordingAudioSink(tap_.get());
        tap_.reset();
        resampler_.reset();
        heard_.clear();
        heardSamples_ = 0;
        renderer_ = nullptr;
        lastEndUs_ = 0;
        log::info("live-voice", "clone recorder detached");
    }
}

void VoiceRecorder::drain() {
    if (!tap_) return;
    asr::AudioTap::Block block;
    while (tap_->pop(block)) {
        const bool changed = renderer_ != block.renderer || block.format != format_;
        const bool gap = lastEndUs_ && std::abs(block.playoutUs - lastEndUs_) > 150000;
        if (changed || gap) resampler_.reset();
        renderer_ = block.renderer;
        format_ = block.format;
        lastEndUs_ = block.playoutUs + qint64(block.frames) * 1000000 / asr::inputRate;
        if (!resampler_.convert(block, samples_) || samples_.empty()) continue;
        heard_.push_back({block.playoutUs, samples_});
        heardSamples_ += samples_.size();
        while (heardSamples_ > keepSamples && !heard_.empty()) {
            heardSamples_ -= heard_.front().pcm.size();
            heard_.pop_front();
        }
    }
}

std::vector<float> VoiceRecorder::clip(qint64 beginUs, qint64 endUs) {
    drain();
    std::vector<float> out;
    if (endUs <= beginUs || endUs - beginUs > maxClipUs) return out;
    for (const auto& chunk : heard_) {
        const qint64 chunkEnd = chunk.playoutUs + qint64(chunk.pcm.size()) * 1000000 / asr::sampleRate;
        if (chunkEnd <= beginUs || chunk.playoutUs >= endUs) continue;
        const auto first = size_t(std::max<qint64>(0, (beginUs - chunk.playoutUs) * asr::sampleRate / 1000000));
        const auto last = size_t(std::clamp<qint64>((endUs - chunk.playoutUs) * asr::sampleRate / 1000000,
                                                    0, qint64(chunk.pcm.size())));
        if (first < last) out.insert(out.end(), chunk.pcm.begin() + qsizetype(first), chunk.pcm.begin() + qsizetype(last));
    }
    trimQuiet(out);
    return out;
}
}
