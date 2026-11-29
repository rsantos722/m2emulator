#pragma once

#include <string_view>

#include "m2/bus/memory_map.h"
#include "m2/common/types.h"

namespace m2 {

/// Supported 3DO M2 / M2X hardware platform variants.
enum class HardwareProfile : u8 {
    ConsumerFZ35S = 0,  // Panasonic FZ-35S consumer / prototype (8 MiB, dual PPC602 @ 66.67 MHz)
    DevKit16MB,         // M2 Developer Kit / Accelerator (16 MiB SDRAM, debug serial)
    KonamiArcade,       // Konami M2 Arcade (FZ-20B1AK + PWB403045B: JAMMA, 93C46, CR-583 ATAPI)
    KioskM2X,           // Panasonic M2/M2X Kiosk (FZ-21S / FZ-55: 16 MiB, MPEG card, serial/touch)
};

enum class VideoStandard : u8 {
    Ntsc = 0,
    Pal,
};

struct MachineProfileSpec {
    HardwareProfile profile = HardwareProfile::ConsumerFZ35S;
    std::string_view name = "ConsumerFZ35S";
    u32 cpu_clock_hz = 66666667U;
    u32 bus_clock_hz = 33333333U;
    u32 sdram_bytes = mem::kSdram8MiB;
    bool dual_cpu = true;
    bool has_mpeg_unit = true;
    VideoStandard video_standard = VideoStandard::Ntsc;
};

constexpr MachineProfileSpec GetProfileSpec(HardwareProfile profile) noexcept {
    switch (profile) {
        case HardwareProfile::ConsumerFZ35S:
            return MachineProfileSpec{
                HardwareProfile::ConsumerFZ35S,
                "Consumer FZ-35S",
                66666667U,
                33333333U,
                mem::kSdram8MiB,
                true,
                true,
                VideoStandard::Ntsc,
            };
        case HardwareProfile::DevKit16MB:
            return MachineProfileSpec{
                HardwareProfile::DevKit16MB,
                "M2 DevKit (16 MiB)",
                66666667U,
                33333333U,
                mem::kSdram16MiB,
                true,
                true,
                VideoStandard::Ntsc,
            };
        case HardwareProfile::KonamiArcade:
            return MachineProfileSpec{
                HardwareProfile::KonamiArcade,
                "Konami M2 Arcade",
                66666667U,
                33333333U,
                mem::kSdram8MiB,
                true,
                false,
                VideoStandard::Ntsc,
            };
        case HardwareProfile::KioskM2X:
            return MachineProfileSpec{
                HardwareProfile::KioskM2X,
                "Panasonic M2/M2X Kiosk",
                66666667U,
                33333333U,
                mem::kSdram16MiB,
                true,
                true,
                VideoStandard::Ntsc,
            };
    }
    return MachineProfileSpec{};
}

}  // namespace m2
