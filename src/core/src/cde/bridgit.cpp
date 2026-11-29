#include "m2/cde/bridgit.h"

#include <string>

#include "m2/bus/address_bus.h"

namespace m2 {

Bridgit::Bridgit(AddressBus& bus) : bus_(bus) {}

void Bridgit::Reset(PhysAddr debugger_info_addr) {
    debugger_info_addr_ = debugger_info_addr;
    int_status_ = 0;
    int_enable_ = 0;
    misc_reg_ = 0;
    monitor_query_ = false;
    host_cycles_ = 0;
}

void Bridgit::AdvanceCycles(CycleCount cycles) {
    ServiceMonitor();
    // Host latency is deliberately nonzero: an inline reply can complete an
    // IOReq while Portfolio still marks it IO_INTERNAL during dispatch.
    if (host_cycles_ == 0) return;
    if (cycles < host_cycles_) { host_cycles_ -= cycles; return; }
    host_cycles_ = 0;
    ServiceHost();
}

void Bridgit::ServiceHost() {
    // Service the debug-ROM mailbox. Host filesystem requests fail
    // explicitly; HOST_CD exposes the same read-only mounted image.
    if (const u8* info = bus_.SdramPointer(debugger_info_addr_, 0x20U)) {
        if (ReadBe32(info) != kDebuggerMagic) { return; }
        u8* request = bus_.SdramPointer(ReadBe32(info + 0x18), 32);
        u8* reply = bus_.SdramPointer(ReadBe32(info + 0x10), 32);
        if (request && reply) {
            for (unsigned i = 0; i < 32; ++i) reply[i] = 0;
            reply[1] = request[1]; reply[2] = request[2];
            u32 error = 0xffffffffU;
            u32 actual = 0;
            if (request[1] == 5 && disc_) {
                const u8 command = request[2];
                if (command == 0) {
                    error = 0; actual = disc_->SectorCount();
                    WriteBe32(reply + 12, 2048);
                    WriteBe32(reply + 16, 1);
                } else if (command == 1) {
                    const u32 length = ReadBe32(request + 16);
                    const u32 sector = ReadBe32(request + 20);
                    const u32 address = ReadBe32(request + 12);
                    if (length % 2048U == 0 && sector <= disc_->SectorCount() &&
                        length / 2048U <= disc_->SectorCount() - sector) {
                        if (u8* dst = bus_.SdramPointer(address, length)) {
                            error = 0;
                            for (u32 i = 0; i < length / 2048U; ++i) {
                                if (!disc_->ReadSector(sector + i, std::span<u8>(dst + i * 2048U, 2048))) { error = 0xffffffffU; break; }
                                actual += 2048U;
                            }
                        }
                    }
                } else if (command == 2) error = 0;
            }
            WriteBe32(reply + 4, error);
            WriteBe32(reply + 8, actual);
            WriteBe32(reply + 28, ReadBe32(request + 28));
            request[0] = 0; reply[0] = 1;
        }
    }
}

// The debug OS stops on every module/task notification even without a GUI
// debugger. Query its cause through the documented monitor mailbox before
// accepting lifecycle notifications; faults remain stopped for inspection.
void Bridgit::ServiceMonitor() {
    if (!monitor_query_) return;
    const u8* info = bus_.SdramPointer(debugger_info_addr_, 0x38);
    if (!info || ReadBe32(info) != kDebuggerMagic) return;
    u8* in = bus_.SdramPointer(ReadBe32(info + 0x28), 12);
    const u8* out = bus_.SdramPointer(ReadBe32(info + 0x30), 16);
    if (!in || !out || ReadBe32(in) != 0 || ReadBe32(out) != 15U) return;
    const u32 cause = ReadBe32(out + 8);
    if (cause == 4U || cause == 13U || cause == 14U || cause == 15U)
        WriteBe32(in, 9U); // IN_AcceptMonMsg
    monitor_query_ = false;
}

u32 Bridgit::Read32(PhysAddr offset, CpuId) {
    switch (offset) {
        case 0x0000U: return kDeviceId;
        case 0x0024U: return int_status_;
        case 0x0028U: return int_enable_;
        case 0x0034U: return misc_reg_;  // BR_MISC_REG (0 => DEBUGGER_ACK() is true)
        default:      return 0;
    }
}

void Bridgit::Write32(PhysAddr offset, u32 value, CpuId) {
    switch (offset) {
        case 0x0024U: int_status_ |= value; break;
        case 0x0424U: int_status_ &= ~value; break;
        case 0x0028U: int_enable_ |= value; break;
        case 0x0428U: int_enable_ &= ~value; break;
        case 0x0034U:
            if (value == 0) monitor_query_ = false;
            if (value == 0x00828000U) {
                const u8* info = bus_.SdramPointer(debugger_info_addr_, 0x38);
                if (info && ReadBe32(info) == kDebuggerMagic) {
                    u8* in = bus_.SdramPointer(ReadBe32(info + 0x28), 12);
                    if (in) { WriteBe32(in, 18U); monitor_query_ = true; }
                }
            }
            if (value == 0x00818000U) host_cycles_ = 4096U;
            // DEBUGGER_SENDCHARS(num) writes ((num << 16) | 0x8000) where num in 1..64.
            if ((value & 0xFFFFU) == 0x8000U) {
                const u32 count = (value >> 16U) & 0xFFFFU;
                if (count >= 1U && count <= 64U) {
                    const u8* dbg_info = bus_.SdramPointer(debugger_info_addr_, 0x28U);
                    if (dbg_info != nullptr && ReadBe32(dbg_info) == kDebuggerMagic) {
                        const PhysAddr printf_ptr = ReadBe32(dbg_info + 0x20U);
                        const u32 printf_size = ReadBe32(dbg_info + 0x24U);
                        const u32 clamped = (printf_size > 0 && count > printf_size) ? printf_size : count;
                        if (const u8* chars = bus_.SdramPointer(printf_ptr, clamped)) {
                            if (on_console_) {
                                on_console_(std::string_view(reinterpret_cast<const char*>(chars), clamped));
                            }
                        }
                    }
                }
            }
            // Immediately acknowledge so DEBUGGER_ACK() never stalls.
            misc_reg_ = 0;
            break;
        default:
            break;
    }
}

}  // namespace m2
