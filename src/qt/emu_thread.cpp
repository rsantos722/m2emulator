#include "emu_thread.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <span>
#include <utility>

namespace m2::qt {
EmuThread::Lock::Lock(EmuThread& owner) : owner_(owner) {
    {
        // Announce first, so the emulator waits instead of grabbing the
        // machine again as soon as its current frame ends.
        const std::scoped_lock state(owner_.state_mutex_);
        ++owner_.waiters_;
    }
    lock_ = std::unique_lock(owner_.machine_mutex_);
}

EmuThread::Lock::~Lock() {
    lock_.unlock();
    {
        const std::scoped_lock state(owner_.state_mutex_);
        --owner_.waiters_;
    }
    owner_.state_changed_.notify_all();
}

EmuThread::EmuThread(std::unique_ptr<Machine>& machine, SDL_AudioStream* audio)
    : machine_(machine), audio_(audio) {}

EmuThread::~EmuThread() { Stop(); }

void EmuThread::Start(std::function<void()> on_frame, std::function<void()> on_limit) {
    on_frame_ = std::move(on_frame);
    on_limit_ = std::move(on_limit);
    thread_ = std::thread([this] { Run(); });
}

void EmuThread::Stop() {
    if (!thread_.joinable()) return;
    {
        const std::scoped_lock state(state_mutex_);
        quit_ = true;
    }
    state_changed_.notify_all();
    thread_.join();
}

void EmuThread::SetRunState(bool running, bool uncapped) {
    {
        const std::scoped_lock state(state_mutex_);
        if (running_ == running && uncapped_ == uncapped) return;
        running_ = running;
        uncapped_ = uncapped;
        if (running) steps_ = 0;
    }
    state_changed_.notify_all();
}

void EmuThread::Step() {
    {
        const std::scoped_lock state(state_mutex_);
        if (running_) return;
        ++steps_;
    }
    state_changed_.notify_all();
}

void EmuThread::SetMaxFrames(u64 frames) {
    const std::scoped_lock state(state_mutex_);
    max_frames_ = frames;
}

void EmuThread::SubmitInput(const InputFrame& input, i32 mouse_dx, i32 mouse_dy) {
    const std::scoped_lock lock(input_mutex_);
    input_ = input;
    mouse_dx_ += mouse_dx;
    mouse_dy_ += mouse_dy;
}

bool EmuThread::TakeFrame(VideoFrame& front) {
    const std::scoped_lock lock(frame_mutex_);
    const auto now = std::chrono::steady_clock::now();
    VideoFrame* newest = nullptr;
    for (auto& frame : pending_)
        if (frame.sequence != 0 && frame.due <= now && (!newest || frame.sequence > newest->sequence)) newest = &frame;
    if (!newest) return false;
    std::swap(front, *newest);
    newest->sequence = 0;
    for (auto& frame : pending_)
        if (frame.sequence < front.sequence) frame.sequence = 0;
    return true;
}

std::optional<std::chrono::nanoseconds> EmuThread::NextFrameDelay() {
    const std::scoped_lock lock(frame_mutex_);
    const VideoFrame* next = nullptr;
    for (const auto& frame : pending_)
        if (frame.sequence != 0 && (!next || frame.due < next->due)) next = &frame;
    if (!next) return std::nullopt;
    return std::max(std::chrono::nanoseconds{0},
                    std::chrono::nanoseconds(next->due - std::chrono::steady_clock::now()));
}

void EmuThread::DropFrames() {
    const std::scoped_lock lock(frame_mutex_);
    for (auto& frame : pending_) frame.sequence = 0;
}

void EmuThread::ApplyInput() {
    InputFrame input;
    i32 dx = 0, dy = 0;
    {
        const std::scoped_lock lock(input_mutex_);
        input = input_;
        dx = std::exchange(mouse_dx_, 0);
        dy = std::exchange(mouse_dy_, 0);
    }
    auto& machine = *machine_;
    auto& port = machine.Bulldog().ControllerPort();
    if (input.arcade) {
        machine.SetArcadeInputs(input.jamma);
        for (u32 gun = 0; gun < input.guns.size(); ++gun) machine.SetArcadeGun(gun, input.guns[gun]);
    }
    for (u32 pad = 0; pad < input.pads.size(); ++pad) {
        machine.SetControlPadConnected(pad, input.pad_connected[pad]);
        machine.SetControlPadState(pad, input.pads[pad]);
    }
    if (input.flightstick)
        port.SetFlightstickState(input.stick[0], input.stick[1], input.stick[2], input.stick_buttons);
    if (input.lightgun)
        port.SetLightgunState(input.gun_report.counter, input.gun_report.hits, input.gun_report.buttons);
    if (input.mouse)
        port.UpdateMouse(dx + input.mouse_rate_x, dy + input.mouse_rate_y, input.mouse_buttons);
}

void EmuThread::Publish(std::chrono::steady_clock::time_point due) {
    const auto fb = machine_->CurrentFramebuffer();
    if (!fb.rgba8888 || !fb.width || !fb.height) return;
    const std::size_t count = static_cast<std::size_t>(fb.width) * fb.height;
    const std::span picture(fb.rgba8888, count);
    if (!std::ranges::equal(picture, last_picture_)) {
        last_picture_.assign(picture.begin(), picture.end());
        pictures_drawn_.fetch_add(1, std::memory_order_relaxed);
    }
    back_.pixels.resize(count);
    std::memcpy(back_.pixels.data(), fb.rgba8888, count * sizeof(u32));
    back_.width = fb.width;
    back_.height = fb.height;
    back_.sequence = ++sequence_;
    back_.due = due;
    const std::scoped_lock lock(frame_mutex_);
    // Takes a free buffer, or the oldest frame's if the view has fallen behind.
    std::swap(back_, *std::min_element(pending_.begin(), pending_.end(),
                                       [](const auto& a, const auto& b) { return a.sequence < b.sequence; }));
}

void EmuThread::Run() {
    using Clock = std::chrono::steady_clock;
    auto deadline = Clock::now();
    for (;;) {
        {
            std::unique_lock state(state_mutex_);
            state_changed_.wait(state, [this] { return quit_ || ((running_ || steps_ > 0) && waiters_ == 0); });
            if (quit_) return;
        }

        bool stepped = false, uncapped = false, limit = false;
        std::chrono::nanoseconds frame_time{};
        {
            const std::scoped_lock machine(machine_mutex_);
            {
                // The UI may have stopped or paused while we waited for the machine.
                const std::scoped_lock state(state_mutex_);
                if (!running_) {
                    if (steps_ == 0) continue;
                    --steps_;
                    stepped = true;
                }
                uncapped = uncapped_;
            }
            ApplyInput();
            machine_->RunFrame();
            machine_->DrainStereoSamples(audio_buffer_);
            audio_.SetStretch(audio_stretch_.load(std::memory_order_relaxed));
            audio_.Push(audio_buffer_);
            frame_time = std::chrono::nanoseconds(
                1000000000ULL * machine_->CyclesPerFrame() / machine_->ProfileSpec().cpu_clock_hz);
            // `deadline` is when this frame was scheduled to start. Showing it a fixed time after
            // that, rather than when it finishes, hides uneven host time per frame. Half a frame of
            // slack absorbs a heavy frame; one later than that is shown at once.
            Publish(stepped || uncapped ? Clock::now() : deadline + frame_time * 3 / 2);
            emulated_ns_.fetch_add(frame_time.count(), std::memory_order_relaxed);
            {
                const std::scoped_lock state(state_mutex_);
                limit = max_frames_ > 0 && machine_->FrameCount() >= max_frames_;
            }
        }
        if (on_frame_) on_frame_();
        if (limit) {
            // The run is over; the thread ends here and Stop() just joins it.
            if (on_limit_) on_limit_();
            return;
        }
        if (stepped) continue;

        const auto now = Clock::now();
        if (uncapped) {
            deadline = now;
            continue;
        }
        // Guest load is uneven, so a late frame keeps its place in the schedule and the following
        // lighter frames make up the time. Falling further behind than this (sustained slowness, or
        // a resume after a pause) restarts the schedule rather than racing to catch up.
        constexpr int kMaxCatchUpFrames = 4;
        deadline += frame_time;
        if (now > deadline + kMaxCatchUpFrames * frame_time) deadline = now;
        if (deadline > now)
            SDL_DelayPrecise(static_cast<Uint64>(std::chrono::duration_cast<std::chrono::nanoseconds>(deadline - now).count()));
    }
}
}
