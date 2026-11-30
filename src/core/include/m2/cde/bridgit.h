#pragma once

#include <functional>
#include <array>
#include <deque>
#include <filesystem>
#include <map>
#include <string>
#include <memory>
#include "m2/media/disc_image.h"
#include <string_view>

#include "m2/bus/mmio_device.h"
#include "m2/common/types.h"

namespace m2 {

class AddressBus;

/// Bridgit host/debugger bridge mapped at PowerBus slot 3 (0x03000000).
/// Used by debug M2 Boot ROMs (BUILD_DEBUGGER) to stream console output via
/// BR_MISC_REG (0x034) and DebuggerInfo in top-of-SDRAM.
class Bridgit final : public MmioDevice {
public:
    using ConsoleCallback = std::function<void(std::string_view text)>;

    explicit Bridgit(AddressBus& bus);

    void MountDisc(std::shared_ptr<const DiscImage> disc) { disc_ = std::move(disc); }
    // An export supplies /remote; an empty root exposes only the empty,
    // read-only /host debugger namespace and never accesses host paths.
    void SetHostFsRoot(std::filesystem::path root);
    void QueueConsoleCommand(std::string command);
    void Reset(PhysAddr debugger_info_addr = 0x407FFF00U);
    void SetConsoleCallback(ConsoleCallback cb) { on_console_ = std::move(cb); }

    [[nodiscard]] std::string_view Name() const noexcept override { return "Bridgit"; }
    void ServiceMonitor();
    void AdvanceCycles(CycleCount cycles);
    u32 Read32(PhysAddr offset, CpuId requester = CpuId::Master) override;
    void Write32(PhysAddr offset, u32 value, CpuId requester = CpuId::Master) override;

private:
    static constexpr u32 kDeviceId = 0x00020000U;  // BR_DEVICE_ID_TYPE = 2
    static constexpr u32 kDebuggerMagic = 0xE36CA3C8U;

    std::shared_ptr<const DiscImage> disc_;
    AddressBus& bus_;
    PhysAddr debugger_info_addr_ = 0x407FFF00U;
    u32 int_status_ = 0;
    u32 int_enable_ = 0;
    u32 misc_reg_ = 0;
    bool monitor_query_ = false;
    CycleCount host_cycles_ = 0;
    void ServiceHost();
    void ServiceConsole();
    void ServiceFileSystem(const u8* request, u8* reply);
    std::filesystem::path host_root_;
    std::map<u32, std::filesystem::path> host_tokens_;
    u32 next_token_ = 1;
    std::deque<std::string> console_commands_;
    std::deque<std::array<u8, 32>> console_requests_;
    ConsoleCallback on_console_;
};

}  // namespace m2
