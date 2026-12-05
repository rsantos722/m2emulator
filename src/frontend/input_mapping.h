#pragma once
#include <cstdint>
namespace m2::frontend {
struct LightgunReport {
    std::uint32_t counter = 0, buttons = 0;
    std::uint8_t hits = 0;
};
// Nominal NTSC timing for the legacy lightgun, independent of CPU speed.
// Timing constants: https://github.com/libretro/opera-libretro/blob/master/libopera/opera_pbus.c
// M2 titles may still need their own gun calibration, just as on hardware.
inline LightgunReport MapLightgun(int x, int y, int width, int height, bool trigger, bool reload) {
    LightgunReport report;
    report.buttons = trigger || reload ? 0x80000000U : 0;
    if (reload || x < 0 || y < 0 || x >= width || y >= height || width <= 0 || height <= 0) return report;
    const auto column = static_cast<std::uint64_t>(x) * 320U / static_cast<unsigned>(width);
    const auto line = static_cast<std::uint64_t>(y) * 240U / static_cast<unsigned>(height);
    report.counter = static_cast<std::uint32_t>(12835U + (line * 12707U + column * 10300U / 320U) / 10U);
    report.hits = 31;
    return report;
}
}
