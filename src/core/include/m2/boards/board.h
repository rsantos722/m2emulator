#pragma once

#include <memory>
#include <string_view>

#include "m2/bus/mmio_device.h"
#include "m2/machine/machine_profile.h"

namespace m2 {

/// Board-specific hardware expansion attached to BioBus (0x30000000..0x3FFFFFFF)
/// and platform I/O hooks. Isolates Konami M2 arcade hardware (JAMMA, 93C46 EEPROM,
/// ATAPI CR-583 CD-ROM, lightguns) and Panasonic M2/M2X kiosk hardware (touchscreen,
/// serial/PCMCIA, MPEG cards) from the shared BDA + PPC602 + CDE core.
class BoardExpansion : public MmioDevice {
public:
    virtual void Reset() = 0;
    [[nodiscard]] virtual HardwareProfile Profile() const noexcept = 0;
};

std::unique_ptr<BoardExpansion> CreateBoardExpansion(HardwareProfile profile);

}  // namespace m2
