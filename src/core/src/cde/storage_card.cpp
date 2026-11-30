#include "m2/cde/storage_card.h"

#include <algorithm>

namespace m2 {
namespace {
constexpr u32 kIconRomAddress = 0x800000;
constexpr u32 kReset = 4, kCardless = 8, kAttention = 16, kInputFull = 32;
constexpr u8 kNewCard = 1, kProtocolError = 2;
}

void StorageCard::Insert(std::span<const u8> config_rom, MemoryType type) {
    rom_.fill(0xff);
    std::copy_n(config_rom.begin(), std::min(config_rom.size(), rom_.size()), rom_.begin());
    type_ = type;
    media_.assign(kCapacity, type == MemoryType::Flash ? 0xff : 0);
    attention_ = kNewCard;
    dirty_ = false;
    ResetController();
}

void StorageCard::EndTransfer() noexcept {
    transfer_ = Transfer::Idle;
    remaining_ = header_bytes_ = 0;
    response_pending_ = false;
}

void StorageCard::ResetController() noexcept {
    slot_ = 4;
    controller_ = 0;
    EndTransfer();
}

u32 StorageCard::Status() const noexcept {
    if (!Selected()) return controller_ | kCardless;
    const bool reading = remaining_ != 0 &&
                         (transfer_ == Transfer::Config || transfer_ == Transfer::Read);
    return controller_ | (attention_ ? kAttention : 0U) |
           (reading || response_pending_ ? kInputFull : 0U);
}

u8 StorageCard::ReadByte() noexcept {
    if (response_pending_) {
        response_pending_ = false;
        return response_;
    }
    if (remaining_ == 0) return 0xff;
    u8 value = 0xff;
    if (transfer_ == Transfer::Read && address_ < media_.size()) {
        value = media_[address_];
    } else if (transfer_ == Transfer::Config) {
        // The Venturi configuration bytes precede the separate signed icon ROM.
        const std::array<u8, 5> config{0, static_cast<u8>(type_), 0, 0, 0};
        if (address_ < config.size()) value = config[address_];
        if (address_ >= kIconRomAddress && address_ - kIconRomAddress < rom_.size())
            value = rom_[address_ - kIconRomAddress];
    } else if (transfer_ == Transfer::Write) {
        return 0xff;
    }
    ++address_;
    if (--remaining_ == 0) EndTransfer();
    return value;
}

void StorageCard::WriteStatus(u32 value) noexcept {
    if (value & kReset) ResetController();
    controller_ = value & 7U;
}

void StorageCard::Send(u32 packet) noexcept {
    if (controller_ & kReset) return;
    if (packet == 0 || packet == 0x304) {
        EndTransfer();
        if (packet == 0x304) slot_ = 4;
        return;
    }
    if ((packet & ~0x0cU) == 0x340) {
        EndTransfer();
        slot_ = (packet >> 2U) & 3U;
        return;
    }
    if (!Selected()) return;
    if (packet == 0x380 || packet == 0x3a0) {
        EndTransfer();
        response_pending_ = true;
        response_ = packet == 0x380 ? 0 : attention_;
        if (packet == 0x3a0) attention_ = 0;
    } else if ((packet & 0x300U) == 0x200U) {
        WriteByte(static_cast<u8>(packet));
    }
}

void StorageCard::WriteByte(u8 byte) noexcept {
    if (remaining_ != 0) {
        if (transfer_ != Transfer::Write) return;
        if (type_ == MemoryType::Sram) {
            media_[address_] = byte;
            dirty_ = true;
        } else {
            page_[address_ % kPageSize] = byte;
            // The AT29C programming cycle replaces a complete sector, including
            // the internal erase. An interrupted sector is left unchanged.
            if (address_ % kPageSize == kPageSize - 1U) {
                std::copy(page_.begin(), page_.end(), media_.begin() + address_ - (kPageSize - 1U));
                dirty_ = true;
            }
        }
        ++address_;
        if (--remaining_ == 0) EndTransfer();
        return;
    }

    if (transfer_ == Transfer::Idle) {
        switch (byte) {
        case 0x00: transfer_ = Transfer::Read; break;
        case 0x01: transfer_ = Transfer::Config; break;
        case 0x80: transfer_ = Transfer::Write; break;
        default: attention_ |= kProtocolError; break;
        }
        return;
    }

    header_[header_bytes_++] = byte;
    if (header_bytes_ != header_.size()) return;
    address_ = (static_cast<u32>(header_[0]) << 16U) | (static_cast<u32>(header_[1]) << 8U) |
               header_[2];
    remaining_ = (static_cast<u32>(header_[3]) << 8U) + header_[4] + 1U;
    if (transfer_ == Transfer::Write &&
        (address_ + remaining_ > media_.size() ||
         (type_ == MemoryType::Flash && (address_ % kPageSize || remaining_ % kPageSize)))) {
        attention_ |= kProtocolError;
        EndTransfer();
    }
}

}  // namespace m2
