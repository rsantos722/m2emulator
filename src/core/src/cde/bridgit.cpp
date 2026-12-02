#include "m2/cde/bridgit.h"

#include <string>
#include <algorithm>
#include <fstream>
#include <limits>
#include <vector>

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
    host_tokens_.clear();
    next_token_ = 1;
    console_requests_.clear();
}

void Bridgit::AdvanceCycles(CycleCount cycles) {
    ServiceMonitor();
    ServiceConsole();
    // Host latency is deliberately nonzero: an inline reply can complete an
    // IOReq while Portfolio still marks it IO_INTERNAL during dispatch.
    if (host_cycles_ == 0) return;
    if (cycles < host_cycles_) { host_cycles_ -= cycles; return; }
    host_cycles_ = 0;
    ServiceHost();
}

void Bridgit::ServiceHost() {
    // The shared receive channel must remain intact until the guest consumes it.
    bus_.DmaRead(debugger_info_addr_, 0x20U);
    if (const u8* info = bus_.SdramPointer(debugger_info_addr_, 0x20U)) {
        if (ReadBe32(info) != kDebuggerMagic) { return; }
        const u32 request_address = ReadBe32(info + 0x18);
        const u32 reply_address = ReadBe32(info + 0x10);
        u8* request = bus_.SdramPointer(request_address, 32);
        u8* reply = bus_.SdramPointer(reply_address, 32);
        if (request == nullptr || reply == nullptr) { return; }
        // Observe both request stores and the guest's reply acknowledgement.
        bus_.DmaRead(request_address, 32);
        bus_.DmaRead(reply_address, 32);
        if (!request[0]) { return; }
        if (reply[0]) { host_cycles_ = 64; return; }
        if (request[1] == 6 && request[2] == 0) {
            std::array<u8, 32> pending{};
            std::copy_n(request, 32, pending.begin());
            console_requests_.push_back(pending);
            bus_.DmaWrite(request_address, 32);
            request[0] = 0;
            ServiceConsole();
            return;
        }
        bus_.DmaWrite(reply_address, 32);
        std::fill_n(reply, 32, u8{0});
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
                        bus_.DmaWrite(address, length);
                        for (u32 i = 0; i < length / 2048U; ++i) {
                            if (!disc_->ReadSector(sector + i, std::span<u8>(dst + i * 2048U, 2048))) { error = 0xffffffffU; break; }
                            actual += 2048U;
                        }
                    }
                }
            } else if (command == 2) error = 0;
        }
        if (request[1] == 2) {
            ServiceFileSystem(request, reply);
            error = ReadBe32(reply + 4);
            actual = ReadBe32(reply + 8);
        }
        WriteBe32(reply + 4, error);
        WriteBe32(reply + 8, actual);
        WriteBe32(reply + 28, ReadBe32(request + 28));
        bus_.DmaWrite(request_address, 32);
        request[0] = 0;
        reply[0] = 1;
    }
}

void Bridgit::SetHostFsRoot(std::filesystem::path root) {
    std::error_code ec;
    host_root_ = root.empty() ? std::filesystem::path{} : std::filesystem::canonical(root, ec);
    if (ec || !std::filesystem::is_directory(host_root_, ec)) host_root_.clear();
    host_tokens_.clear();
    next_token_ = 1;
}

void Bridgit::QueueConsoleCommand(std::string command) {
    console_commands_.push_back(std::move(command));
}

void Bridgit::ServiceConsole() {
    if (console_requests_.empty() || console_commands_.empty()) return;
    bus_.DmaRead(debugger_info_addr_, 32);
    const u8* info = bus_.SdramPointer(debugger_info_addr_, 32);
    if (!info || ReadBe32(info) != kDebuggerMagic) return;
    const u32 reply_address = ReadBe32(info + 16);
    u8* reply = bus_.SdramPointer(reply_address, 32);
    if (!reply) return;
    bus_.DmaRead(reply_address, 32);
    if (reply[0]) return;
    const auto& request = console_requests_.front();
    const u32 capacity = ReadBe32(request.data() + 16);
    u8* dst = bus_.SdramPointer(ReadBe32(request.data() + 12), capacity);
    bus_.DmaWrite(reply_address, 32);
    std::fill_n(reply, 32, u8{0});
    reply[1] = 6;
    WriteBe32(reply + 28, ReadBe32(request.data() + 28));
    if (!dst || capacity == 0 || console_commands_.front().size() > capacity) {
        WriteBe32(reply + 4, 0xffffffffU);
    } else {
        const auto& command = console_commands_.front();
        bus_.DmaWrite(ReadBe32(request.data() + 12), static_cast<u32>(command.size()));
        std::copy(command.begin(), command.end(), dst);
        WriteBe32(reply + 8, static_cast<u32>(command.size()));
        console_commands_.pop_front();
    }
    console_requests_.pop_front();
    reply[0] = 1;
}

void Bridgit::ServiceFileSystem(const u8* request, u8* reply) {
    // Portfolio file-folio errors: MakeFErr(ER_SEVERE, ER_C_NSTND, code).
    constexpr u32 file_error = 0x80000000U | (42U << 25U) | ((42U * 64U + 55U) << 13U) | (2U << 11U) | 0x100U;
    // Use CD-sized blocks so SDK assets with a 4 KiB-aligned stream block
    // (such as mad.stream) also meet the guest DataStream alignment check.
    constexpr u32 block_size = DiscImage::kSectorSize;
    u32 error = file_error | 1U; // FILE_ERR_NOFILE, including directory end
    u32 actual = 0;
    const u8 command = request[2];
    const u32 token = ReadBe32(request + 24);
    const u32 offset = ReadBe32(request + 20);
    const u32 length = ReadBe32(request + 16);
    u8* dst = length ? bus_.SdramPointer(ReadBe32(request + 12), length) : nullptr;
    const auto copy_result = [&](const u8* data, std::size_t size) {
        if (!dst) { error = file_error | 7U; return; }
        actual = static_cast<u32>(std::min<std::size_t>(length, size));
        bus_.DmaWrite(ReadBe32(request + 12), actual);
        std::copy_n(data, actual, dst);
        error = 0;
    };
    try {
        if (command == 0) {
            if (offset == 0) {
                const std::string name = host_root_.empty() ? "host" : "remote";
                copy_result(reinterpret_cast<const u8*>(name.c_str()), name.size() + 1);
                if (!error) {
                    host_tokens_[next_token_] = host_root_;
                    WriteBe32(reply + 12, next_token_++);
                }
            }
        } else if (const auto it = host_tokens_.find(token); it != host_tokens_.end()) {
            // Revalidate canonical paths at use time, including symlink targets.
            const auto confined = [&](const std::filesystem::path& path) {
                const auto canonical = std::filesystem::canonical(path);
                auto root_it = host_root_.begin();
                auto path_it = canonical.begin();
                for (; root_it != host_root_.end(); ++root_it, ++path_it)
                    if (path_it == canonical.end() || *root_it != *path_it) return std::filesystem::path{};
                return canonical;
            };
            // Debug ROMs advertise HOST regardless of exported directories.
            // Keep that service available as an empty read-only "host" volume
            // when there is no export. DIPIR searches specifically for "remote"
            // and will skip this volume, leaving the disc as the boot source.
            // The kernel can mount it and retain the advertised host driver,
            // whose SDK implementation does not unregister its VBL callback
            // when the last filesystem mount fails and its module is unloaded.
            const bool virtual_root = host_root_.empty();
            auto path = virtual_root ? std::filesystem::path{} : confined(it->second);
            if (!virtual_root && path.empty()) { WriteBe32(reply + 4, error); return; }
            if (command == 2 || command == 16) {
                host_tokens_.erase(it);
                error = 0;
            } else if (command == 1 || command == 6 || command == 7 || command == 11) {
                if (command == 1 || command == 6) {
                    const u32 size = ReadBe32(request + 8);
                    const u32 name_address = ReadBe32(request + 4);
                    if (size != 0 && size <= 256) bus_.DmaRead(name_address, size);
                    const u8* name = size && size <= 256 ? bus_.SdramPointer(name_address, size) : nullptr;
                    if (!name) { WriteBe32(reply + 4, file_error | 7U); return; }
                    const auto end = std::find(name, name + size, u8{0});
                    if (end == name + size) { WriteBe32(reply + 4, file_error | 4U); return; }
                    const std::string component(reinterpret_cast<const char*>(name), static_cast<std::size_t>(end - name));
                    const std::filesystem::path child(component);
                    if (child.is_absolute()) { WriteBe32(reply + 4, error); return; }
                    if (virtual_root) {
                        if (component != "." && component != "..") { WriteBe32(reply + 4, error); return; }
                    } else path = confined(path / child);
                } else if (command == 7) {
                    if (virtual_root) { WriteBe32(reply + 4, error); return; }
                    std::vector<std::filesystem::path> entries;
                    for (const auto& entry : std::filesystem::directory_iterator(path)) entries.push_back(entry.path());
                    std::sort(entries.begin(), entries.end());
                    if (offset == 0 || offset > entries.size()) { WriteBe32(reply + 4, error); return; }
                    path = confined(entries[offset - 1]);
                }
                if (!virtual_root && path.empty()) { WriteBe32(reply + 4, error); return; }
                const bool directory = virtual_root || std::filesystem::is_directory(path);
                if (!directory && !std::filesystem::is_regular_file(path)) { WriteBe32(reply + 4, error); return; }
                if (command == 1) {
                    host_tokens_[next_token_] = path;
                    WriteBe32(reply + 12, next_token_++);
                    error = 0;
                } else {
                    const auto size = directory ? 0U : std::filesystem::file_size(path);
                    if (size > std::numeric_limits<u32>::max()) { WriteBe32(reply + 4, file_error | 7U); return; }
                    const u32 bytes = static_cast<u32>(size);
                    const u32 blocks = static_cast<u32>((size + block_size - 1) / block_size);
                    const u32 flags = directory ? 0x2bU : 2U;
                    std::array<u8, 80> data{};
                    if (command == 11) { // FileStatus (40-byte DeviceStatus prefix)
                        data[0] = 4; data[2] = 3;
                        WriteBe32(data.data() + 4, 68);
                        WriteBe32(data.data() + 8, block_size);
                        WriteBe32(data.data() + 12, blocks);
                        WriteBe32(data.data() + 40, bytes);
                        WriteBe32(data.data() + 48, flags);
                        WriteBe32(data.data() + 52, directory ? 0x2a646972U : 0x20202020U);
                        copy_result(data.data(), 68);
                    } else {
                        WriteBe32(data.data(), flags);
                        WriteBe32(data.data() + 8, directory ? 0x2a646972U : 0x20202020U);
                        WriteBe32(data.data() + 12, block_size);
                        WriteBe32(data.data() + 16, bytes);
                        WriteBe32(data.data() + 20, blocks);
                        const auto name = virtual_root ? std::string{"host"} : path.filename().string();
                        std::copy_n(name.begin(), std::min<std::size_t>(name.size(), 31), data.begin() + 36);
                        copy_result(data.data(), data.size());
                    }
                }
            } else if (command == 9) {
                if (!virtual_root && dst && std::filesystem::is_regular_file(path)) {
                    std::ifstream file(path, std::ios::binary);
                    file.seekg(static_cast<std::streamoff>(static_cast<u64>(offset) * block_size));
                    bus_.DmaWrite(ReadBe32(request + 12), length);
                    std::fill_n(dst, length, u8{0});
                    file.read(reinterpret_cast<char*>(dst), static_cast<std::streamsize>(length));
                    if (!file.bad()) { actual = static_cast<u32>(file.gcount()); error = 0; }
                }
            } else if (command == 12) {
                std::array<u8, 104> data{};
                // Only report block size and mount name; no invented free space.
                WriteBe32(data.data(), 0x28);
                const std::string mount_name = virtual_root ? "host" : "remote";
                std::copy_n(mount_name.c_str(), mount_name.size() + 1, data.begin() + 44);
                WriteBe32(data.data() + 84, block_size);
                copy_result(data.data(), data.size());
            } else {
                error = file_error | 12U; // FILE_ERR_READONLY for mutations
            }
        }
    } catch (const std::filesystem::filesystem_error&) {
        error = file_error | 1U;
    }
    WriteBe32(reply + 4, error);
    WriteBe32(reply + 8, actual);
}

// The debug OS stops on every module/task notification even without a GUI
// debugger. Query its cause through the documented monitor mailbox before
// accepting lifecycle notifications; faults remain stopped for inspection.
void Bridgit::ServiceMonitor() {
    if (!monitor_query_) return;
    bus_.DmaRead(debugger_info_addr_, 0x38);
    const u8* info = bus_.SdramPointer(debugger_info_addr_, 0x38);
    if (!info || ReadBe32(info) != kDebuggerMagic) return;
    const u32 in_address = ReadBe32(info + 0x28);
    const u32 out_address = ReadBe32(info + 0x30);
    u8* in = bus_.SdramPointer(in_address, 12);
    const u8* out = bus_.SdramPointer(out_address, 16);
    if (!in || !out) return;
    bus_.DmaRead(in_address, 12);
    bus_.DmaRead(out_address, 16);
    if (ReadBe32(in) != 0 || ReadBe32(out) != 15U) return;
    const u32 cause = ReadBe32(out + 8);
    if (cause == 4U || cause == 13U || cause == 14U || cause == 15U) {
        bus_.DmaWrite(in_address, 4);
        WriteBe32(in, 9U); // IN_AcceptMonMsg
    }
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
                bus_.DmaRead(debugger_info_addr_, 0x38);
                const u8* info = bus_.SdramPointer(debugger_info_addr_, 0x38);
                if (info && ReadBe32(info) == kDebuggerMagic) {
                    const u32 in_address = ReadBe32(info + 0x28);
                    u8* in = bus_.SdramPointer(in_address, 12);
                    if (in) {
                        bus_.DmaWrite(in_address, 4);
                        WriteBe32(in, 18U);
                        monitor_query_ = true;
                    }
                }
            }
            if (value == 0x00818000U) host_cycles_ = 4096U;
            // DEBUGGER_SENDCHARS(num) writes ((num << 16) | 0x8000) where num in 1..64.
            if ((value & 0xFFFFU) == 0x8000U) {
                const u32 count = (value >> 16U) & 0xFFFFU;
                if (count >= 1U && count <= 64U) {
                    bus_.DmaRead(debugger_info_addr_, 0x28U);
                    const u8* dbg_info = bus_.SdramPointer(debugger_info_addr_, 0x28U);
                    if (dbg_info != nullptr && ReadBe32(dbg_info) == kDebuggerMagic) {
                        const PhysAddr printf_ptr = ReadBe32(dbg_info + 0x20U);
                        const u32 printf_size = ReadBe32(dbg_info + 0x24U);
                        const u32 clamped = (printf_size > 0 && count > printf_size) ? printf_size : count;
                        bus_.DmaRead(printf_ptr, clamped);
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
