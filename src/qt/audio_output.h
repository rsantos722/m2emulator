#pragma once

#include "m2/common/types.h"
#include <SDL3/SDL.h>
#include <chrono>
#include <memory>
#include <span>
#include <vector>

namespace soundtouch { class SoundTouch; }

namespace m2::qt {

/// Feeds emulated audio to the host device. With time stretching on, output
/// tempo follows emulation speed and the queue level, so audio slows down
/// (pitch kept) instead of breaking up when emulation falls behind real time.
/// Used only from the emulation thread, or while it holds no frame.
class AudioOutput {
public:
    explicit AudioOutput(SDL_AudioStream* stream);
    ~AudioOutput();
    AudioOutput(const AudioOutput&) = delete;
    AudioOutput& operator=(const AudioOutput&) = delete;

    void SetStretch(bool enabled);
    /// Queues one emulated frame of interleaved stereo samples.
    void Push(std::span<const i16> stereo);
    /// Drops queued and in-flight audio, as on pause, stop or boot.
    void Clear();

private:
    using Clock = std::chrono::steady_clock;

    void PushRaw(std::span<const i16> stereo);
    void PushStretched(std::span<const i16> stereo);
    void DrainStretcher();
    void ResetTiming();
    [[nodiscard]] int QueuedFrames() const;

    SDL_AudioStream* stream_;
    std::unique_ptr<soundtouch::SoundTouch> stretcher_;
    bool stretch_ = true;
    double guest_avg_ = 0.0;      // smoothed emulated seconds per push
    double wall_avg_ = 0.0;       // smoothed wall seconds per push; guest / wall is speed
    double queued_avg_ = 0.0;     // smoothed device queue level, frames
    Clock::time_point last_push_{};
    bool have_last_push_ = false;
    std::vector<float> scratch_in_, scratch_out_;
    std::vector<i16> out_;
};
}
