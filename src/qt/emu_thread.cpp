#include "emu_thread.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <utility>

namespace m2::qt {
namespace {
constexpr int kMaxQueuedAudioBytes = static_cast<int>(Dspp::kSampleRateHz) * 4 / 5;
}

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
    if (ready_.sequence <= front.sequence) return false;
    std::swap(front, ready_);
    return true;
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

void EmuThread::Publish() {
    const auto fb = machine_->CurrentFramebuffer();
    if (!fb.rgba8888 || !fb.width || !fb.height) return;
    const std::size_t count = static_cast<std::size_t>(fb.width) * fb.height;
    back_.pixels.resize(count);
    std::memcpy(back_.pixels.data(), fb.rgba8888, count * sizeof(u32));
    back_.width = fb.width;
    back_.height = fb.height;
    back_.sequence = ++sequence_;
    const std::scoped_lock lock(frame_mutex_);
    std::swap(back_, ready_);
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
            if (audio_ && !audio_buffer_.empty() && SDL_GetAudioStreamQueued(audio_) < kMaxQueuedAudioBytes)
                SDL_PutAudioStreamData(audio_, audio_buffer_.data(),
                                       static_cast<int>(audio_buffer_.size() * sizeof(i16)));
            Publish();
            frames_run_.fetch_add(1, std::memory_order_relaxed);
            frame_time = std::chrono::nanoseconds(
                1000000000ULL * machine_->CyclesPerFrame() / machine_->ProfileSpec().cpu_clock_hz);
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
        // A late frame (or a resume after a pause) restarts the schedule rather than racing to catch up.
        if (now > deadline + frame_time) deadline = now;
        deadline += frame_time;
        if (deadline > now)
            SDL_DelayPrecise(static_cast<Uint64>(std::chrono::duration_cast<std::chrono::nanoseconds>(deadline - now).count()));
    }
}
}
