#pragma once

#include "audio_output.h"
#include "input_mapping.h"
#include "m2/machine/machine.h"
#include <SDL3/SDL.h>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace m2::qt {

/// Guest inputs, mapped on the UI thread and applied before each emulated frame.
struct InputFrame {
    bool arcade = false;
    ArcadeInputs jamma{};
    std::array<ArcadeGun, 2> guns{};
    std::array<ControlPadButtons, 8> pads{};
    std::array<bool, 8> pad_connected{};
    bool flightstick = false;
    std::array<u16, 3> stick{512, 512, 512};
    u32 stick_buttons = 0;
    bool lightgun = false;
    frontend::LightgunReport gun_report{};
    bool mouse = false;
    // Motion from controller axes, applied once per frame. Pointer motion
    // accumulates separately so no movement is lost between frames.
    i32 mouse_rate_x = 0, mouse_rate_y = 0;
    u8 mouse_buttons = 0;
};

/// One copied scanout. Buffers rotate between the emulator and the view, so
/// steady-state presentation allocates nothing.
struct VideoFrame {
    u32 width = 0, height = 0;
    u64 sequence = 0;  // 0 marks a free buffer
    std::chrono::steady_clock::time_point due{};
    std::vector<u32> pixels;
};

/// Runs the machine on its own thread with its own pacing, so UI work never
/// delays a frame. The UI touches the machine only while holding a Lock.
class EmuThread {
public:
    class Lock {
    public:
        explicit Lock(EmuThread& owner);
        ~Lock();
        Lock(const Lock&) = delete;
        Lock& operator=(const Lock&) = delete;

    private:
        EmuThread& owner_;
        std::unique_lock<std::mutex> lock_;
    };

    EmuThread(std::unique_ptr<Machine>& machine, SDL_AudioStream* audio);
    ~EmuThread();
    EmuThread(const EmuThread&) = delete;
    EmuThread& operator=(const EmuThread&) = delete;

    /// on_frame runs on the emulation thread after a frame is published;
    /// on_limit runs there once the frame limit is reached.
    void Start(std::function<void()> on_frame, std::function<void()> on_limit);
    /// Joins the thread. Never call it while holding a Lock.
    void Stop();

    [[nodiscard]] Lock Acquire() { return Lock(*this); }
    void SetRunState(bool running, bool uncapped);
    void Step();
    void SetMaxFrames(u64 frames);
    /// Takes effect before the next frame's audio is queued.
    void SetAudioStretch(bool enabled) { audio_stretch_.store(enabled, std::memory_order_relaxed); }
    /// Drops queued audio. Call only while holding a Lock.
    void ClearAudio() { audio_.Clear(); }
    void SubmitInput(const InputFrame& input, i32 mouse_dx, i32 mouse_dy);
    /// Swaps in the newest frame that is due, if any.
    bool TakeFrame(VideoFrame& front);
    /// Time until the next finished frame is due, or nothing if none is waiting.
    [[nodiscard]] std::optional<std::chrono::nanoseconds> NextFrameDelay();
    /// Forgets frames not yet shown, so a new machine never shows the old one's picture.
    /// Call only while holding a Lock.
    void DropFrames();
    /// Emulated time run so far. Against wall time this is the emulation speed.
    [[nodiscard]] std::chrono::nanoseconds EmulatedTime() const {
        return std::chrono::nanoseconds(emulated_ns_.load(std::memory_order_relaxed));
    }
    /// Scanouts whose picture differed from the one before. Games often draw less
    /// than once per video field, so this is their frame rate, not the field rate.
    [[nodiscard]] u64 PicturesDrawn() const { return pictures_drawn_.load(std::memory_order_relaxed); }

private:
    void Run();
    void ApplyInput();
    void Publish(std::chrono::steady_clock::time_point due);

    std::unique_ptr<Machine>& machine_;
    AudioOutput audio_;
    std::vector<i16> audio_buffer_;
    std::atomic<bool> audio_stretch_{true};
    std::thread thread_;
    std::function<void()> on_frame_, on_limit_;

    std::mutex machine_mutex_;

    std::mutex state_mutex_;
    std::condition_variable state_changed_;
    bool quit_ = false, running_ = false, uncapped_ = false;
    int steps_ = 0, waiters_ = 0;
    u64 max_frames_ = 0;

    std::mutex input_mutex_;
    InputFrame input_;
    i32 mouse_dx_ = 0, mouse_dy_ = 0;

    std::mutex frame_mutex_;
    VideoFrame back_;
    std::array<VideoFrame, 3> pending_;
    u64 sequence_ = 0;

    std::vector<u32> last_picture_;
    std::atomic<u64> pictures_drawn_{0};
    std::atomic<std::chrono::nanoseconds::rep> emulated_ns_{0};
};
}
