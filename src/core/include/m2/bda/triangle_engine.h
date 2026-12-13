#pragma once
#include "m2/bus/mmio_device.h"
#include "m2/common/types.h"

#include <array>
#include <functional>
#include <map>
#include <vector>
namespace m2 {
class AddressBus;
/// Deterministic Bulldog command processor and software reference renderer.
class TriangleEngine final : public MmioDevice {
  public:
    static constexpr std::size_t kTramSizeBytes = 16384;
    static constexpr std::size_t kPipEntries = 256;
    // Draw-state histogram bits. Counts describe valid, rasterized triangles;
    // covered samples include scissor/depth/discard rejects and cost two clocks.
    static constexpr u32 kRasterTextured = 1, kRasterBlended = 2, kRasterDepth = 4,
                         kRasterSourceRead = 8, kRasterFlatColor = 16;
    // host_ns is the host time spent rasterizing, measured only while
    // statistics are enabled.
    struct RasterModeStats {
        u64 triangles = 0, covered_pixels = 0, host_ns = 0;
    };
    struct BlendStats {
        u64 triangles = 0, covered_pixels = 0, general_covered_pixels = 0;
        u64 specialized_covered_pixels = 0, host_ns = 0;
    };
    struct RasterStats {
        u64 triangles = 0, bounding_box_pixels = 0, covered_pixels = 0;
        u64 fast_path_triangles = 0, fast_path_pixels = 0, host_ns = 0;
        std::array<RasterModeStats, 32> modes{};
        // A multiplier control, B multiplier control, ALU operation/scale.
        std::map<std::array<u32, 3>, BlendStats> blends;
    };
    explicit TriangleEngine(AddressBus& bus);
    void Reset();
    /// Advance by CPU clocks (Bulldog/PowerBus runs at half this rate).
    void AdvanceCycles(CycleCount cycles) {
        // Called every CPU cycle. Keep the idle and pipeline-drain cases
        // inline; they are exactly the slow path's early returns.
        if (executing_ || (!running_ && work_cycles_ == 0)) return;
        if (work_cycles_ > cycles) {
            work_cycles_ -= cycles;
            return;
        }
        AdvanceCyclesSlow(cycles);
    }
    /// Cycles AdvanceCycles() can consume on its inline paths alone, without
    /// fetching a word or completing an instruction.
    [[nodiscard]] CycleCount CyclesBeforeEvent() const noexcept {
        if (executing_) return 0;
        if (!running_ && work_cycles_ == 0) return ~CycleCount{0};
        return work_cycles_ != 0 ? work_cycles_ - 1U : 0;
    }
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
    /// Host-only counters survive guest resets; clear them at capture boundaries.
    void SetRasterStatsEnabled(bool enabled) noexcept { raster_stats_enabled_ = enabled; }
    void ClearRasterStats() noexcept { raster_stats_ = {}; }
    [[nodiscard]] const RasterStats& GetRasterStats() const noexcept { return raster_stats_; }
    /// Diagnostic reference path for pixel/timing comparisons.
    void SetRasterFastPathEnabled(bool enabled) noexcept { raster_fast_path_enabled_ = enabled; }

  private:
    void AdvanceCyclesSlow(CycleCount cycles);
    struct Vertex {
        float x = 0, y = 0, r = 1, g = 1, b = 1, a = 1, w = 1, u = 0, v = 0;
    };
    using Color = std::array<float, 5>;
    /// Per-triangle texture state. Texture registers cannot change while a
    /// triangle is being drawn, so the format decode and constants are built
    /// once instead of on every textured pixel.
    struct TextureState {
        u32 cd = 0, ad = 0;
        bool literal = false, color = false, alpha = false, ssb = false;
        u32 bits = 0, umask = 0, vmask = 0, width = 0, height = 0, lod = 0;
        u32 filter_word = 0, control = 0;
        std::array<u32, 4> level_base{};
        struct Level {
            u32 width = 1, height = 1, umask = 0, vmask = 0, base_bits = 0;
            float scale = 1;
        };
        std::array<Level, 4> levels{};
        u32 palette_color = 0, palette_alpha = 0, palette_ssb = 0;
        Color constant0{}, constant1{};
        bool packed16 = false, packed32 = false, point_only = false, needs_pip = true;
        /// Texels of 1..8 bits are cached by raw field value; see texel_cache_.
        bool texel_cache = false;
    };
    u32& Reg(u32 offset) { return registers_[(offset & 0xfffcU) / 4U]; }
    void UpdateInterrupts();
    void Execute();
    void FinishInstruction();
    void Control(u32 value, u32 data);
    void LoadTexture();
    void DrawTriangle(Vertex a, Vertex b, Vertex c, bool textured, bool perspective);
    [[nodiscard]] TextureState PrepareTexture() const;
    Color Texture(float u, float v, float footprint, const TextureState& state) const;
    AddressBus& bus_;
    bool raster_stats_enabled_ = false;
    bool raster_fast_path_enabled_ = true;
    RasterStats raster_stats_{};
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
    /// Per-triangle cache of packed results for constant-fragment blends,
    /// keyed by the raw source pixel. A stamp of zero is never current, and
    /// the stamp advances per triangle so stale entries need no clearing.
    struct BlendMemoEntry {
        u32 key = 0, value = 0, stamp = 0;
    };
    static constexpr std::size_t kBlendMemoEntries = 4096;
    [[nodiscard]] static std::size_t BlendMemoSlot(u32 raw) noexcept {
        return ((raw * 0x9E3779B1U) >> 20U) & (kBlendMemoEntries - 1U);
    }
    std::vector<BlendMemoEntry> blend_memo_;
    /// Interpolated attributes of one covered span, computed before shading
    /// (fast path only). Spans lie inside the destination, at most 2047
    /// pixels wide. Holds kSpanAttributeCount arrays of kMaxSpanPixels.
    static constexpr std::size_t kMaxSpanPixels = 2048;
    static constexpr std::size_t kSpanAttributeCount = 10;
    std::vector<float> span_attributes_;
    /// Per-triangle routed texel colors keyed by the raw TRAM field. With at
    /// most eight bits per texel, SSB, alpha, color/index and the PIP and
    /// constant routing all derive from that field and triangle-constant
    /// registers. PrepareTexture advances the stamp; zero is never current.
    struct TexelCacheEntry {
        Color color{};
        u32 stamp = 0;
    };
    mutable std::array<TexelCacheEntry, 256> texel_cache_{};
    mutable u32 texel_cache_stamp_ = 0;
    u32 blend_memo_stamp_ = 0;
    u32 retained_count_ = 0;
    u32 active_header_ = 0, remaining_ = 0, register_offset_ = 0;
    u32 vertex_words_ = 0, buffered_words_ = 0;
    std::array<u32, 9> vertex_buffer_{};
};
} // namespace m2
