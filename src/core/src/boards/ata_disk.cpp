#include "ata_disk.h"

#include <algorithm>
#include <string_view>
#include <utility>

namespace m2 {
namespace {

constexpr u8 kReady = 0x40, kSeekComplete = 0x10, kDataRequest = 8, kError = 1;
constexpr u8 kAbort = 4, kIdNotFound = 0x10, kUncorrectable = 0x40;

}  // namespace

bool AtaDisk::Load(const std::filesystem::path& path, std::string& error) {
    std::fstream image(path, std::ios::binary | std::ios::in | std::ios::out | std::ios::ate);
    if (!image) {
        error = "Failed to open writable IDE disk image: " + path.string();
        return false;
    }
    const auto length = image.tellg();
    if (length <= 0 || static_cast<u64>(length) % kSectorSize != 0 ||
        static_cast<u64>(length) / kSectorSize > (1U << 28U)) {
        error = "Expected a nonempty IDE disk image of whole 512-byte sectors: " + path.string();
        return false;
    }
    image_ = std::move(image);
    sectors_ = static_cast<u32>(static_cast<u64>(length) / kSectorSize);
    cylinders_ = static_cast<u16>(std::clamp(sectors_ / (kHeads * kTrackSectors), 1U, 16383U));
    Reset();
    error.clear();
    return true;
}

void AtaDisk::Reset() {
    status_ = kReady | kSeekComplete;
    error_ = count_ = sector_ = 1;
    features_ = cylinder_low_ = cylinder_high_ = device_ = control_ = 0;
    data_position_ = lba_ = remaining_ = 0;
    multiple_sectors_ = 0;
    block_remaining_ = 0;
    interrupt_ = writing_ = false;
}

u8 AtaDisk::ReadRegister(PhysAddr offset) {
    switch (offset) {
        case 2: return error_;
        case 4: return count_;
        case 6: return sector_;
        case 8: return cylinder_low_;
        case 10: return cylinder_high_;
        case 12: return device_;
        case 14: interrupt_ = false; return status_;
        case 28: return status_;
        default: return 0;
    }
}

void AtaDisk::WriteRegister(PhysAddr offset, u8 value) {
    switch (offset) {
        case 2: features_ = value; break;
        case 4: count_ = value; break;
        case 6: sector_ = value; break;
        case 8: cylinder_low_ = value; break;
        case 10: cylinder_high_ = value; break;
        case 12: device_ = value; break;
        case 14: if (!(control_ & 4U)) Execute(value); break;
        case 28:
            if (value & 4U) status_ = 0x80;
            else if (control_ & 4U) Reset();
            control_ = value;
            break;
        default: break;
    }
}

void AtaDisk::Finish(u8 error) {
    error_ = error;
    status_ = static_cast<u8>(kReady | kSeekComplete | (error ? kError : 0));
    interrupt_ = true;
    remaining_ = 0;
    writing_ = false;
}

void AtaDisk::Execute(u8 command) {
    interrupt_ = false;
    remaining_ = 0;
    writing_ = false;
    switch (command) {
        case 0xec: Identify(); break;
        case 0x20: case 0x21: case 0x30: case 0x31: case 0x40: case 0x41:
        case 0xc4: case 0xc5: {
            const bool multiple = command == 0xc4 || command == 0xc5;
            if (multiple && multiple_sectors_ == 0) { Finish(kAbort); break; }
            lba_ = LogicalSector();
            const u32 count = count_ ? count_ : 256U;
            if (lba_ >= sectors_ || count > sectors_ - lba_) { Finish(kIdNotFound); break; }
            if ((command & 0xf0U) == 0x40U) { Finish(); break; } // READ VERIFY
            error_ = 0;
            remaining_ = count;
            block_sectors_ = multiple ? multiple_sectors_ : 1U;
            block_remaining_ = std::min(block_sectors_, remaining_);
            writing_ = (command & 0xf0U) == 0x30U || command == 0xc5;
            if (writing_) {
                data_position_ = 0;
                status_ = kReady | kSeekComplete | kDataRequest;
            } else {
                TransmitSector(true);
            }
            break;
        }
        case 0xc6: // SET MULTIPLE MODE
            if (count_ > kMaxMultiple || (count_ & (count_ - 1U)) != 0) {
                Finish(kAbort);
            } else {
                multiple_sectors_ = count_;
                Finish();
            }
            break;
        case 0x90: // EXECUTE DEVICE DIAGNOSTIC
            Reset();
            error_ = 1;
            interrupt_ = true;
            break;
        case 0x91: // INITIALIZE DEVICE PARAMETERS (same CHS geometry)
            Finish(count_ == kTrackSectors && (device_ & 15U) + 1U == kHeads ? 0 : kAbort);
            break;
        case 0xef: // SET FEATURES: transfer mode or disable write cache
            Finish(features_ == 0x03 || features_ == 0x82 ? 0 : kAbort);
            break;
        case 0xe5: count_ = 0xff; Finish(); break; // CHECK POWER MODE
        case 0xe7: image_.flush(); Finish(image_ ? 0 : kUncorrectable); break; // FLUSH CACHE
        default:
            if ((command & 0xf0U) == 0x70U) Finish(); // SEEK
            else Finish(kAbort);
            break;
    }
}

u32 AtaDisk::LogicalSector() const noexcept {
    const u32 cylinder = (u32{cylinder_high_} << 8U) | cylinder_low_;
    const u32 head = device_ & 15U;
    if (device_ & 0x40U) return (head << 24U) | (cylinder << 8U) | sector_;
    if (sector_ == 0 || sector_ > kTrackSectors || cylinder >= cylinders_) return sectors_;
    return (cylinder * kHeads + head) * kTrackSectors + sector_ - 1U;
}

void AtaDisk::Identify() {
    data_.fill(0);
    auto set_word = [this](std::size_t word, u16 value) {
        data_[word * 2U] = static_cast<u8>(value);
        data_[word * 2U + 1U] = static_cast<u8>(value >> 8U);
    };
    constexpr std::string_view model = "M2 IDE Disk";
    set_word(0, 0x0040);
    set_word(1, cylinders_);
    set_word(3, kHeads);
    set_word(6, kTrackSectors);
    set_word(47, 0x8000U | kMaxMultiple);
    for (std::size_t i = 0; i < 40; i += 2) {
        const auto hi = static_cast<u8>(i < model.size() ? model[i] : ' ');
        const auto lo = static_cast<u8>(i + 1U < model.size() ? model[i + 1U] : ' ');
        set_word(27 + i / 2U, static_cast<u16>((hi << 8U) | lo));
    }
    set_word(49, 0x0200); // LBA supported
    set_word(53, 1);
    set_word(54, cylinders_);
    set_word(55, kHeads);
    set_word(56, kTrackSectors);
    const u32 chs_sectors = u32{cylinders_} * kHeads * kTrackSectors;
    set_word(57, static_cast<u16>(chs_sectors));
    set_word(58, static_cast<u16>(chs_sectors >> 16U));
    set_word(59, static_cast<u16>(0x0100U | multiple_sectors_));
    set_word(60, static_cast<u16>(sectors_));
    set_word(61, static_cast<u16>(sectors_ >> 16U));
    data_position_ = 0;
    error_ = 0;
    status_ = kReady | kSeekComplete | kDataRequest;
    interrupt_ = true;
}

void AtaDisk::TransmitSector(bool interrupt) {
    image_.clear();
    image_.seekg(static_cast<std::streamoff>(lba_) * kSectorSize);
    if (!image_.read(reinterpret_cast<char*>(data_.data()), kSectorSize)) {
        Finish(kUncorrectable);
        return;
    }
    data_position_ = 0;
    status_ = kReady | kSeekComplete | kDataRequest;
    if (interrupt) interrupt_ = true;
}

void AtaDisk::CompleteSector() {
    ++lba_;
    --remaining_;
    --block_remaining_;
    --count_;
    if (device_ & 0x40U) {
        sector_ = static_cast<u8>(lba_);
        cylinder_low_ = static_cast<u8>(lba_ >> 8U);
        cylinder_high_ = static_cast<u8>(lba_ >> 16U);
        device_ = static_cast<u8>((device_ & 0xf0U) | ((lba_ >> 24U) & 15U));
    } else {
        sector_ = static_cast<u8>((lba_ % kTrackSectors) + 1U);
        device_ = static_cast<u8>((device_ & 0xf0U) | ((lba_ / kTrackSectors) % kHeads));
        const u32 cylinder = lba_ / (kTrackSectors * kHeads);
        cylinder_low_ = static_cast<u8>(cylinder);
        cylinder_high_ = static_cast<u8>(cylinder >> 8U);
    }
}

bool AtaDisk::StartNextBlock() noexcept {
    if (block_remaining_ != 0) return false;
    block_remaining_ = std::min(block_sectors_, remaining_);
    return true;
}

u16 AtaDisk::ReadData() {
    if (!(status_ & kDataRequest) || writing_) return 0;
    const u16 data = ReadBe16(data_.data() + data_position_);
    data_position_ += 2;
    if (data_position_ == data_.size()) {
        if (remaining_ != 0) CompleteSector();
        if (remaining_ != 0) TransmitSector(StartNextBlock());
        else status_ = kReady | kSeekComplete;
    }
    return data;
}

void AtaDisk::WriteData(u16 value) {
    if (!(status_ & kDataRequest) || !writing_) return;
    WriteBe16(data_.data() + data_position_, value);
    data_position_ += 2;
    if (data_position_ != data_.size()) return;
    image_.clear();
    image_.seekp(static_cast<std::streamoff>(lba_) * kSectorSize);
    if (!image_.write(reinterpret_cast<const char*>(data_.data()), kSectorSize) || !image_.flush()) {
        Finish(kUncorrectable);
        return;
    }
    CompleteSector();
    if (remaining_ == 0) Finish();
    else {
        data_position_ = 0;
        if (StartNextBlock()) interrupt_ = true;
    }
}

}  // namespace m2
