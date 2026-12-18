#include "audio_output.h"
#include "m2/bda/dspp.h"
#include <SoundTouch.h>
#include <algorithm>

namespace m2::qt {
namespace {
constexpr int kRate = static_cast<int>(Dspp::kSampleRateHz);
constexpr int kBytesPerFrame = 2 * static_cast<int>(sizeof(i16));
// Device queue the stretcher steers toward, and the ceiling past which a
// frame is dropped (only reachable when running uncapped with stretching off).
constexpr int kTargetFrames = kRate * 80 / 1000;
constexpr int kMaxFrames = kRate / 5;
// Gaps longer than this are pauses or stalls, not a measure of speed.
constexpr double kMaxSpeedSampleSeconds = 0.25;
constexpr double kSpeedSmoothing = 0.1;
// Starting point for the averages, so playback begins at normal speed.
constexpr double kNominalFrameSeconds = 1.0 / 60.0;
constexpr double kQueueSmoothing = 0.05;
// How strongly the queue level trims tempo around the measured speed.
constexpr double kQueueGain = 0.5;
constexpr double kMinCorrection = 0.8, kMaxCorrection = 1.25;
constexpr double kMinTempo = 0.05, kMaxTempo = 8.0;
}

AudioOutput::AudioOutput(SDL_AudioStream* stream)
    : stream_(stream), stretcher_(std::make_unique<soundtouch::SoundTouch>()) {
    stretcher_->setSampleRate(kRate);
    stretcher_->setChannels(2);
    // Short windows keep latency low; these are the values PCSX2 and
    // DuckStation settled on for game audio.
    stretcher_->setSetting(SETTING_SEQUENCE_MS, 30);
    stretcher_->setSetting(SETTING_SEEKWINDOW_MS, 20);
    stretcher_->setSetting(SETTING_OVERLAP_MS, 10);
    stretcher_->setSetting(SETTING_USE_QUICKSEEK, 0);
    stretcher_->setSetting(SETTING_USE_AA_FILTER, 0);
    ResetTiming();
}

AudioOutput::~AudioOutput() = default;

void AudioOutput::SetStretch(bool enabled) {
    if (stretch_ == enabled) return;
    if (stretch_) DrainStretcher();
    stretcher_->clear();
    ResetTiming();
    stretch_ = enabled;
}

void AudioOutput::Push(std::span<const i16> stereo) {
    if (!stream_ || stereo.size() < 2) return;
    if (stretch_) PushStretched(stereo);
    else PushRaw(stereo);
}

void AudioOutput::Clear() {
    stretcher_->clear();
    if (stream_) SDL_ClearAudioStream(stream_);
    ResetTiming();
}

int AudioOutput::QueuedFrames() const { return SDL_GetAudioStreamQueued(stream_) / kBytesPerFrame; }

void AudioOutput::ResetTiming() {
    guest_avg_ = wall_avg_ = kNominalFrameSeconds;
    queued_avg_ = kTargetFrames;
    have_last_push_ = false;
}

void AudioOutput::PushRaw(std::span<const i16> stereo) {
    if (QueuedFrames() < kMaxFrames)
        SDL_PutAudioStreamData(stream_, stereo.data(), static_cast<int>(stereo.size_bytes()));
}

void AudioOutput::PushStretched(std::span<const i16> stereo) {
    const std::size_t frames = stereo.size() / 2;
    const auto now = Clock::now();
    if (have_last_push_) {
        const double wall = std::chrono::duration<double>(now - last_push_).count();
        if (wall > 0.0 && wall < kMaxSpeedSampleSeconds) {
            const double guest = static_cast<double>(frames) / kRate;
            // Smooth both times rather than their ratio: frame intervals are uneven, and an
            // average of ratios overstates speed and drains the queue.
            guest_avg_ += kSpeedSmoothing * (guest - guest_avg_);
            wall_avg_ += kSpeedSmoothing * (wall - wall_avg_);
        }
    }
    last_push_ = now;
    have_last_push_ = true;

    // Feed forward on measured speed so the queue holds its target at any
    // speed; the queue term absorbs drift between emulated and host clocks.
    const int queued = QueuedFrames();
    queued_avg_ += kQueueSmoothing * (queued - queued_avg_);
    const double correction = std::clamp(
        1.0 + kQueueGain * (queued_avg_ - kTargetFrames) / kTargetFrames, kMinCorrection, kMaxCorrection);
    stretcher_->setTempo(std::clamp(guest_avg_ / wall_avg_ * correction, kMinTempo, kMaxTempo));

    scratch_in_.resize(stereo.size());
    std::transform(stereo.begin(), stereo.end(), scratch_in_.begin(),
                   [](i16 s) { return static_cast<float>(s) * (1.0f / 32768.0f); });
    stretcher_->putSamples(scratch_in_.data(), static_cast<unsigned>(frames));
    if (queued < kMaxFrames) DrainStretcher();
    else stretcher_->clear();
}

void AudioOutput::DrainStretcher() {
    const unsigned ready = stretcher_->numSamples();
    if (ready == 0 || !stream_) return;
    scratch_out_.resize(static_cast<std::size_t>(ready) * 2);
    const unsigned got = stretcher_->receiveSamples(scratch_out_.data(), ready);
    out_.resize(static_cast<std::size_t>(got) * 2);
    std::transform(scratch_out_.begin(), scratch_out_.begin() + static_cast<std::ptrdiff_t>(out_.size()), out_.begin(),
                   [](float s) { return static_cast<i16>(std::clamp(s * 32768.0f, -32768.0f, 32767.0f)); });
    SDL_PutAudioStreamData(stream_, out_.data(), static_cast<int>(out_.size() * sizeof(i16)));
}
}
