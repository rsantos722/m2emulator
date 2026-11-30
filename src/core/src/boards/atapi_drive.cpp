#include "atapi_drive.h"

#include <algorithm>
#include <string_view>
#include <utility>

namespace m2 {
namespace {

constexpr u8 kBusy = 0x80;
constexpr u8 kReady = 0x40;
constexpr u8 kDataRequest = 0x08;
constexpr u8 kError = 0x01;
constexpr u8 kCommand = 0x01;
constexpr u8 kDeviceToHost = 0x02;

}  // namespace

void AtapiDrive::Reset() {
    status_ = kReady;
    error_ = 1;  // Completed diagnostics
    interrupt_reason_ = sector_number_ = 1;
    byte_count_ = 0xeb14;  // ATAPI reset signature
    device_ = control_ = features_ = sense_ = additional_sense_ = sense_qualifier_ = 0;
    packet_bytes_ = data_position_ = data_size_ = phase_end_ = 0;
    read_lba_ = read_remaining_ = 0;
    accepting_packet_ = data_out_ = interrupt_ = media_locked_ = false;
    cd_parameters_ = kDefaultCdParameters;
}

void AtapiDrive::MountDisc(std::shared_ptr<const DiscImage> disc) {
    disc_ = std::move(disc);
    tray_open_ = false;
    Reset();
}

u8 AtapiDrive::ReadRegister(PhysAddr offset) {
    if ((device_ & 0x10U) && offset != 0x0cU) return 0;
    switch (offset) {
        case 0x02: return error_;
        case 0x04: return interrupt_reason_;
        case 0x06: return sector_number_;
        case 0x08: return static_cast<u8>(byte_count_);
        case 0x0a: return static_cast<u8>(byte_count_ >> 8U);
        case 0x0c: return device_;
        case 0x0e: interrupt_ = false; return status_;
        case 0x1c: return status_;
        default: return 0;
    }
}

void AtapiDrive::WriteRegister(PhysAddr offset, u8 value) {
    if (offset == 0x0cU) {
        device_ = value;
        return;
    }
    if (offset == 0x1cU) {
        if (value & 4U) status_ = kBusy;
        else if (control_ & 4U) Reset();
        control_ = value;
        return;
    }
    if ((device_ & 0x10U) || (control_ & 4U)) return;
    switch (offset) {
        case 0x02: features_ = value; break;
        case 0x04: interrupt_reason_ = value; break;
        case 0x06: sector_number_ = value; break;
        case 0x08: byte_count_ = static_cast<u16>((byte_count_ & 0xff00U) | value); break;
        case 0x0a: byte_count_ = static_cast<u16>((byte_count_ & 0x00ffU) | (u32{value} << 8U)); break;
        case 0x0e:
            interrupt_ = false;
            accepting_packet_ = false;
            data_out_ = false;
            read_remaining_ = 0;
            switch (value) {
                case 0x08: // DEVICE RESET
                    Reset();
                    break;
                case 0xa0: // PACKET
                    if (features_ & 1U) { Finish(5, 0x24); break; }
                    host_limit_ = byte_count_ & 0xfffeU;
                    packet_bytes_ = 0;
                    error_ = 0;
                    status_ = kReady | kDataRequest;
                    interrupt_reason_ = kCommand;
                    accepting_packet_ = true;
                    break;
                case 0xa1: // IDENTIFY PACKET DEVICE
                    Identify();
                    break;
                default:
                    Finish(5, 0x20);
                    // IDENTIFY DEVICE against an ATAPI unit reports its signature.
                    if (value == 0xecU) { byte_count_ = 0xeb14; sector_number_ = 1; }
                    break;
            }
            break;
        default: break;
    }
}

void AtapiDrive::Finish(u8 sense, u8 additional_sense, u8 qualifier) {
    if (sense != 0) {
        sense_ = sense;
        additional_sense_ = additional_sense;
        sense_qualifier_ = qualifier;
    }
    status_ = sense ? kReady | kError : kReady;
    error_ = sense ? static_cast<u8>((u32{sense} << 4U) | 4U) : 0;
    interrupt_reason_ = kDeviceToHost | kCommand;
    interrupt_ = true;
    accepting_packet_ = false;
    data_out_ = false;
    data_size_ = data_position_ = phase_end_ = 0;
    read_remaining_ = 0;
}

void AtapiDrive::Identify() {
    data_.fill(0);
    // ATA words appear little-endian in the big-endian BioBus data window.
    auto set_word = [this](std::size_t word, u16 value) {
        data_[word * 2U] = static_cast<u8>(value);
        data_[word * 2U + 1U] = static_cast<u8>(value >> 8U);
    };
    auto set_string = [&set_word](std::size_t first_word, std::size_t words, std::string_view text) {
        auto character = [text](std::size_t index) {
            return static_cast<u8>(index < text.size() ? text[index] : ' ');
        };
        for (std::size_t i = 0; i < words; ++i) {
            set_word(first_word + i, static_cast<u16>((character(i * 2U) << 8U) | character(i * 2U + 1U)));
        }
    };
    set_word(0, 0x8580); // Removable CD/DVD drive, 12-byte packets, polled packet DRQ
    set_string(23, 4, "1.0");
    set_string(27, 20, "M2 ATAPI CD/DVD");
    set_word(49, 0x0200); // LBA
    set_word(53, 2);      // Words 64-70 valid
    set_word(64, 3);      // PIO modes 3 and 4
    host_limit_ = 512;
    error_ = 0;
    BeginData(512);
}

bool AtapiDrive::IsDvd() const noexcept {
    return disc_ && disc_->IsDvd();
}

void AtapiDrive::ExecutePacket() {
    accepting_packet_ = false;
    data_.fill(0);
    const auto need_media = [this]() {
        if (HasMedia()) return true;
        Finish(2, 0x3a);
        return false;
    };
    switch (packet_[0]) {
        case 0x00: // TEST UNIT READY
            if (need_media()) Finish();
            break;
        case 0x03: // REQUEST SENSE
            data_[0] = 0x70;
            data_[2] = sense_;
            data_[7] = 10;
            data_[12] = additional_sense_;
            data_[13] = sense_qualifier_;
            sense_ = additional_sense_ = sense_qualifier_ = 0;
            BeginData(std::min<std::size_t>(18, packet_[4]));
            break;
        case 0x12: { // INQUIRY
            data_[0] = 5;
            data_[1] = 0x80;
            data_[3] = 2;
            data_[4] = 31;
            constexpr std::string_view id = "M2      ATAPI CD/DVD    1.0 ";
            std::copy(id.begin(), id.end(), data_.begin() + 8);
            BeginData(std::min<std::size_t>(36, packet_[4]));
            break;
        }
        case 0x1b: // START STOP UNIT
            if (packet_[4] & 2U) {
                const bool eject = !(packet_[4] & 1U);
                if (eject && media_locked_) { Finish(5, 0x53); break; }
                tray_open_ = eject;
            }
            Finish();
            break;
        case 0x1e: // PREVENT ALLOW MEDIUM REMOVAL
            media_locked_ = (packet_[4] & 1U) != 0;
            Finish();
            break;
        case 0x25: // READ CAPACITY (10)
            if (!need_media()) break;
            WriteBe32(data_.data(), disc_->SectorCount() - 1U);
            WriteBe32(data_.data() + 4, DiscImage::kSectorSize);
            BeginData(8);
            break;
        case 0x28: case 0xa8: case 0xbe: { // READ (10), READ (12), and READ CD
            if (!need_media()) break;
            if (packet_[0] == 0xbe &&
                (IsDvd() || ((packet_[1] & 0x1cU) != 0 && (packet_[1] & 0x1cU) != 8U) ||
                 packet_[9] != 0x10U || packet_[10] != 0)) {
                Finish(5, 0x24); // Cooked images provide Mode 1 user data only.
                break;
            }
            const u32 lba = ReadBe32(packet_.data() + 2);
            u32 count = 0;
            switch (packet_[0]) {
                case 0x28: count = ReadBe16(packet_.data() + 7); break;
                case 0xa8: count = ReadBe32(packet_.data() + 6); break;
                default: count = ReadBe32(packet_.data() + 5) & 0xffffffU; break;
            }
            if (lba > disc_->SectorCount() || count > disc_->SectorCount() - lba) {
                Finish(5, 0x21);
            } else {
                read_lba_ = lba;
                read_remaining_ = count;
                ReadNextSector();
            }
            break;
        }
        case 0x43: { // READ TOC, single data track and lead-out
            if (!need_media()) break;
            const u8 format = packet_[2] & 15U;
            if (IsDvd() || (format != 0 && format != 2) || (packet_[6] > 1 && packet_[6] != 0xaa)) {
                Finish(5, 0x24);
                break;
            }
            if (format == 2) {
                // Full TOC in Q-channel form (session number, A0/A1/A2 and track 1).
                constexpr std::array<u8, 4> points{0xa0, 0xa1, 0xa2, 1};
                constexpr u16 size = 4 + 11 * points.size();
                WriteBe16(data_.data(), size - 2U);
                data_[2] = data_[3] = 1;
                for (std::size_t i = 0; i < points.size(); ++i) {
                    u8* q = data_.data() + 4 + 11 * i;
                    q[0] = 1;
                    q[1] = 0x14;
                    q[3] = points[i];
                    if (i < 2) {
                        q[8] = 1;
                    } else {
                        const u32 frames = i == 2 ? disc_->SectorCount() + 150U : 150U;
                        q[8] = static_cast<u8>(frames / 4500U);
                        q[9] = static_cast<u8>(frames / 75U % 60U);
                        q[10] = static_cast<u8>(frames % 75U);
                    }
                }
                BeginData(std::min<u16>(size, ReadBe16(packet_.data() + 7)));
                break;
            }
            const bool lead_out_only = packet_[6] == 0xaa;
            const auto descriptor = [this](std::size_t offset, u8 track, u32 lba) {
                data_[offset + 1] = 0x14;
                data_[offset + 2] = track;
                if (packet_[1] & 2U) {
                    const u32 frames = lba + 150U;
                    data_[offset + 5] = static_cast<u8>(frames / 4500U);
                    data_[offset + 6] = static_cast<u8>(frames / 75U % 60U);
                    data_[offset + 7] = static_cast<u8>(frames % 75U);
                } else {
                    WriteBe32(data_.data() + offset + 4, lba);
                }
            };
            const u16 size = lead_out_only ? 12 : 20;
            WriteBe16(data_.data(), static_cast<u16>(size - 2U));
            data_[2] = data_[3] = 1;
            if (!lead_out_only) descriptor(4, 1, 0);
            descriptor(lead_out_only ? 4 : 12, 0xaa, disc_->SectorCount());
            BeginData(std::min<u16>(size, ReadBe16(packet_.data() + 7)));
            break;
        }
        case 0x55: { // MODE SELECT (10), CD-ROM parameters page
            const u16 size = ReadBe16(packet_.data() + 7);
            if (!(packet_[1] & 0x10U) || (packet_[1] & 1U) || size > data_.size()) {
                Finish(5, 0x24);
            } else {
                data_out_ = true;
                BeginData(size);
            }
            break;
        }
        case 0x5a: { // MODE SENSE (10)
            if ((packet_[2] & 0x3fU) != 0x0dU || packet_[3] != 0) {
                Finish(5, 0x24);
                break;
            }
            constexpr u16 size = 16;
            WriteBe16(data_.data(), size - 2U);
            data_[2] = HasMedia() && !IsDvd() ? 1 : 0;
            const auto& page = (packet_[2] & 0xc0U) == 0x80U ? kDefaultCdParameters : cd_parameters_;
            std::copy(page.begin(), page.end(), data_.begin() + 8);
            BeginData(std::min<u16>(size, ReadBe16(packet_.data() + 7)));
            break;
        }
        case 0xad: { // READ DVD STRUCTURE, layer zero
            if (!need_media()) break;
            if (!IsDvd()) { Finish(5, 0x30, 2); break; } // Incompatible medium format (CD)
            if (packet_[6] != 0) { Finish(5, 0x24); break; }
            const u16 requested = ReadBe16(packet_.data() + 8);
            if (packet_[7] == 1) {
                // No copyright protection system indicated by this disc image.
                WriteBe16(data_.data(), 6);
                BeginData(std::min<u16>(8, requested));
                break;
            }
            if (packet_[7] != 0) { Finish(5, 0x24); break; }
            constexpr u32 start = 0x30000;
            WriteBe16(data_.data(), 2050);
            data_[4] = 1; // DVD-ROM, part version 1
            data_[5] = 0x0f; // 120 mm disc, maximum rate unspecified
            data_[6] = 1; // One layer of embossed data
            WriteBe32(data_.data() + 8, start);
            WriteBe32(data_.data() + 12, start + disc_->SectorCount() - 1U);
            // Header plus 2048 bytes of physical format information.
            BeginData(std::min<u16>(2052, requested));
            break;
        }
        case 0xbb: // SET CD SPEED: the drive uses its available transfer rate.
            Finish();
            break;
        default: Finish(5, 0x20); break;
    }
}

void AtapiDrive::SelectMode() {
    constexpr std::size_t header_size = 8;
    if (data_size_ != header_size + cd_parameters_.size() || ReadBe16(data_.data() + 6) != 0 ||
        data_[header_size] != 0x0d || data_[header_size + 1] != cd_parameters_.size() - 2U) {
        Finish(5, 0x26); // Invalid field in parameter list
        return;
    }
    std::copy_n(data_.begin() + header_size, cd_parameters_.size(), cd_parameters_.begin());
    Finish();
}

void AtapiDrive::BeginData(std::size_t size) {
    data_size_ = size;
    data_position_ = 0;
    if (size == 0) Finish();
    else NextDataPhase();
}

void AtapiDrive::NextDataPhase() {
    const auto count = std::min<std::size_t>(data_size_ - data_position_, host_limit_ ? host_limit_ : 65536U);
    phase_end_ = data_position_ + count;
    byte_count_ = static_cast<u16>(count);
    interrupt_reason_ = data_out_ ? 0 : kDeviceToHost;
    status_ = kReady | kDataRequest;
    interrupt_ = true;
}

void AtapiDrive::ReadNextSector() {
    if (read_remaining_ == 0) {
        Finish();
    } else if (!disc_->ReadSector(read_lba_, std::span<u8>(data_).first(DiscImage::kSectorSize))) {
        Finish(3, 0x11); // Unrecovered read error
    } else {
        ++read_lba_;
        --read_remaining_;
        BeginData(DiscImage::kSectorSize);
    }
}

u16 AtapiDrive::ReadData() {
    if ((device_ & 0x10U) || !(status_ & kDataRequest) || accepting_packet_ || data_out_) return 0;
    const auto high = static_cast<u16>(data_[data_position_++] << 8U);
    const u16 low = data_position_ < phase_end_ ? data_[data_position_++] : 0;
    if (data_position_ == phase_end_) {
        if (data_position_ == data_size_) ReadNextSector();
        else NextDataPhase();
    }
    return high | low;
}

void AtapiDrive::WriteData(u16 value) {
    if ((device_ & 0x10U) || !(status_ & kDataRequest)) return;
    if (accepting_packet_) {
        packet_[packet_bytes_++] = static_cast<u8>(value >> 8U);
        packet_[packet_bytes_++] = static_cast<u8>(value);
        if (packet_bytes_ == packet_.size()) ExecutePacket();
    } else if (data_out_) {
        data_[data_position_++] = static_cast<u8>(value >> 8U);
        if (data_position_ < phase_end_) data_[data_position_++] = static_cast<u8>(value);
        if (data_position_ == data_size_) SelectMode();
        else if (data_position_ == phase_end_) NextDataPhase();
    }
}

}  // namespace m2
