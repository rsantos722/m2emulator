#pragma once
#include "m2/bus/mmio_device.h"
#include "m2/common/types.h"

#include <array>
#include <functional>
namespace m2 {
class AddressBus;
/// Deterministic Bulldog command processor and software reference renderer.
class TriangleEngine final : public MmioDevice {
  public:
    static constexpr std::size_t kTramSizeBytes = 16384;
    static constexpr std::size_t kPipEntries = 256;
    explicit TriangleEngine(AddressBus& bus);
    void Reset();
    /// Advance by CPU clocks (Bulldog/PowerBus runs at half this rate).
    void AdvanceCycles(CycleCount cycles);
    void SetInterruptCallback(std::function<void(u32, u32)> callback) {
        interrupt_ = std::move(callback);
    }
    [[nodiscard]] std::string_view Name() const noexcept override { return "BDA::TriangleEngine"; }
    u32 Read32(PhysAddr offset, CpuId requester = CpuId::Master) override;
    void Write32(PhysAddr offset, u32 value, CpuId requester = CpuId::Master) override;
    [[nodiscard]] u32 InstructionReadPointer() const noexcept { return irp_; }
    [[nodiscard]] u32 InstructionWritePointer() const noexcept { return iwp_; }
    u32 ReadTram(u32 offset) const;
    void WriteTram(u32 offset, u32 value);

  private:
    struct Vertex {
        float x = 0, y = 0, r = 1, g = 1, b = 1, a = 1, w = 1, u = 0, v = 0;
    };
    using Color = std::array<float, 5>;
    u32& Reg(u32 offset) { return registers_[(offset & 0xfffcU) / 4U]; }
    void UpdateInterrupts();
    void Execute();
    void FinishInstruction();
    void Control(u32 value, u32 data);
    void LoadTexture();
    void DrawTriangle(Vertex a, Vertex b, Vertex c, bool textured, bool perspective);
    Color Texture(float u, float v, float footprint) const;
    AddressBus& bus_;
    std::function<void(u32, u32)> interrupt_;
    u32 irp_ = 0, iwp_ = 0, packet_ = 0, resume_ = 0;
    bool running_ = false, executing_ = false, paused_ = false;
    // All timing is expressed in CPU clocks: two CPU clocks per Bulldog bus clock.
    static constexpr CycleCount kFetchCycles = 2;
    CycleCount work_cycles_ = 0, fetch_cycles_ = kFetchCycles;
    u32 pending_control_ = 0, pending_control_data_ = 0;
    std::array<u32, 16384> registers_{};
    std::array<u8, kTramSizeBytes> tram_{};
    std::array<Vertex, 3> retained_{};
    u32 retained_count_ = 0;
    u32 active_header_ = 0, remaining_ = 0, register_offset_ = 0;
    u32 vertex_words_ = 0, buffered_words_ = 0;
    std::array<u32, 9> vertex_buffer_{};
};
} // namespace m2
