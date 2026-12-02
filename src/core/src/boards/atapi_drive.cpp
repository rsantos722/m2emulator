#include "atapi_drive.h"

#include <algorithm>
#include <limits>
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
constexpr u32 kMsfOffset = 150;
u32 MsfFrames(const u8* msf) {
    return (u32{msf[0]} * 60U + msf[1]) * 75U + msf[2];
}
void WriteMsf(u8* msf, u32 frames) {
    msf[0] = static_cast<u8>(frames / 4500U);
    msf[1] = static_cast<u8>(frames / 75U % 60U);
    msf[2] = static_cast<u8>(frames % 75U);
}
u8 TrackControl(bool audio) { return audio ? 0x10 : 0x14; }

}  // namespace

void AtapiDrive::Reset() {
    status_ = kReady;
    error_ = 1;  // Completed diagnostics
    interrupt_reason_ = sector_number_ = 1;
    byte_count_ = 0xeb14;  // ATAPI reset signature
    device_ = IsSuperDisk() ? 0x10U : 0;
    control_ = features_ = sense_ = additional_sense_ = sense_qualifier_ = 0;
    packet_bytes_ = data_position_ = data_size_ = phase_end_ = 0;
    read_lba_ = read_remaining_ = 0;
    accepting_packet_ = data_out_ = interrupt_ = media_locked_ = false;
    cd_parameters_ = kDefaultCdParameters;
    audio_control_ = kDefaultAudioControl;
    raw_read_ = false;
    unit_attention_ = false;
    StopAudio();
}

void AtapiDrive::MountDisc(std::shared_ptr<const DiscImage> disc) {
    disc_ = std::move(disc);
    tray_open_ = false;
    Reset();
}

void AtapiDrive::EjectDisc() {
    const bool active = accepting_packet_ || data_out_ || data_position_ < data_size_ || read_remaining_ != 0;
    disc_.reset();
    tray_open_ = true;
    StopAudio();
    read_remaining_ = 0;
    data_position_ = data_size_ = phase_end_ = 0;
    accepting_packet_ = data_out_ = false;
    unit_attention_ = true;
    sense_ = 6; additional_sense_ = 0x28; sense_qualifier_ = 0;
    // An idle drive reports UNIT ATTENTION on the next packet command; it
    // does not invent an unsolicited command-completion INTRQ. Abort an
    // outstanding transfer through its normal error-completion interrupt.
    if (active) Finish(6, 0x28);
}
void AtapiDrive::InsertDisc(std::shared_ptr<const DiscImage> disc) {
    EjectDisc();
    disc_ = std::move(disc);
    tray_open_ = !disc_;
}

bool AtapiDrive::LoadFloppy(const std::filesystem::path& path, std::string& error) {
    std::fstream image(path, std::ios::binary | std::ios::in | std::ios::out | std::ios::ate);
    if (!image) {
        error = "Failed to open writable SuperDisk image: " + path.string();
        return false;
    }
    if (image.tellg() != kFloppySectors * kFloppySectorSize) {
        error = "Expected a 1440 KiB floppy image: " + path.string();
        return false;
    }
    floppy_ = std::move(image);
    tray_open_ = false;
    Reset();
    error.clear();
    return true;
}

u8 AtapiDrive::ReadRegister(PhysAddr offset) {
    if (!Selected() && offset != 0x0cU) return 0;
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
    if (!Selected() || (control_ & 4U)) return;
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
                    if (kind_ != Kind::ArcadeOptical && (features_ & 1U)) { Finish(5, 0x24); break; }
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
    // ATAPI peripheral type 0 is a direct-access magnetic disk, type 5 is optical.
    set_word(0, IsSuperDisk() ? 0x8080 : 0x8580);
    set_string(23, 4, "1.0");
    const bool arcade = kind_ == Kind::ArcadeOptical;
    set_string(27, 20, IsSuperDisk() ? "M2 ATAPI SuperDisk" :
        arcade ? "MATSHITA CD-ROM CR-589" : "M2 ATAPI CD/DVD");
    set_word(49, arcade ? 0x0300 : 0x0200); // LBA and board DMA
    if (arcade) set_word(63, 7);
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
    if (unit_attention_ && packet_[0] != 0x03 && packet_[0] != 0x12) {
        unit_attention_ = false;
        Finish(6, 0x28);
        return;
    }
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
            if (sense_ == 6) unit_attention_ = false;
            sense_ = additional_sense_ = sense_qualifier_ = 0;
            BeginData(std::min<std::size_t>(18, packet_[4]));
            break;
        case 0x12: { // INQUIRY
            data_[0] = IsSuperDisk() ? 0 : 5;
            data_[1] = 0x80;
            data_[3] = 2;
            data_[4] = 31;
            const std::string_view id = IsSuperDisk() ? "M2      ATAPI SuperDisk 1.0 " :
                kind_ == Kind::ArcadeOptical ? "MATSHITACD-ROM CR-589   GS0N" : "M2      ATAPI CD/DVD    1.0 ";
            std::copy(id.begin(), id.end(), data_.begin() + 8);
            BeginData(std::min<std::size_t>(36, packet_[4]));
            break;
        }
        case 0x1b: // START STOP UNIT
            if (packet_[4] & 2U) {
                const bool eject = !(packet_[4] & 1U);
                if (eject && media_locked_) { Finish(5, 0x53); break; }
                if (!IsSuperDisk() && tray_open_ != eject) unit_attention_ = true;
                tray_open_ = eject;
                if (eject) StopAudio();
            }
            if (!(packet_[4] & 1U)) StopAudio();
            Finish();
            break;
        case 0x1e: // PREVENT ALLOW MEDIUM REMOVAL
            media_locked_ = (packet_[4] & 1U) != 0;
            Finish();
            break;
        case 0x23: // READ FORMAT CAPACITIES
            if (!IsSuperDisk()) { Finish(5, 0x20); break; }
            data_[3] = 8;
            WriteBe32(data_.data() + 4, kFloppySectors);
            data_[8] = HasMedia() ? 2 : 3; // Formatted medium or no medium
            WriteBe16(data_.data() + 10, kFloppySectorSize);
            BeginData(std::min<u16>(12, ReadBe16(packet_.data() + 7)));
            break;
        case 0x25: // READ CAPACITY (10)
            if (!need_media()) break;
            WriteBe32(data_.data(), (IsSuperDisk() ? kFloppySectors : disc_->SectorCount()) - 1U);
            WriteBe32(data_.data() + 4, IsSuperDisk() ? kFloppySectorSize : DiscImage::kSectorSize);
            BeginData(8);
            break;
        case 0x28: case 0x2a: case 0xa8: case 0xbe: { // READ/WRITE (10), READ (12), READ CD
            if ((packet_[0] == 0x2a && !IsSuperDisk()) ||
                (IsSuperDisk() && packet_[0] == 0xbe)) { Finish(5, 0x20); break; }
            if (!need_media()) break;
            raw_read_ = packet_[0] == 0xbe && disc_->HasRawSectors() &&
                        (packet_[9] == 0xf8U || ((packet_[1] & 0x1cU) == 4U && packet_[9] == 0x10U));
            if (packet_[0] == 0xbe && (IsDvd() || packet_[10] != 0 ||
                (!raw_read_ && (((packet_[1] & 0x1cU) != 0 && (packet_[1] & 0x1cU) != 8U) ||
                                packet_[9] != 0x10U)))) {
                Finish(5, 0x24);
                break;
            }
            const u32 lba = ReadBe32(packet_.data() + 2);
            u32 count = 0;
            switch (packet_[0]) {
                case 0x28: case 0x2a: count = ReadBe16(packet_.data() + 7); break;
                case 0xa8: count = ReadBe32(packet_.data() + 6); break;
                default: count = ReadBe32(packet_.data() + 5) & 0xffffffU; break;
            }
            const u32 sectors = IsSuperDisk() ? kFloppySectors : disc_->SectorCount();
            if (lba > sectors || count > sectors - lba) {
                Finish(5, 0x21);
            } else {
                read_lba_ = lba;
                read_remaining_ = count;
                if (packet_[0] == 0x2a && count != 0) {
                    data_out_ = true;
                    BeginData(kFloppySectorSize);
                } else {
                    ReadNextSector();
                }
            }
            break;
        }
        case 0x42: // READ SUB-CHANNEL
            if (IsSuperDisk()) { Finish(5, 0x20); break; }
            if (need_media()) ReadSubchannel();
            break;
        case 0x43: // READ TOC/PMA/ATIP
            if (IsSuperDisk()) { Finish(5, 0x20); break; }
            if (need_media()) ReadToc();
            break;
        case 0x45: case 0xa5: { // PLAY AUDIO (10 / 12)
            if (IsSuperDisk()) { Finish(5, 0x20); break; }
            if (!need_media()) break;
            const u32 start = ReadBe32(packet_.data() + 2);
            const u32 count = packet_[0] == 0x45 ? ReadBe16(packet_.data() + 7) : ReadBe32(packet_.data() + 6);
            const u32 lba = start == std::numeric_limits<u32>::max() ? audio_lba_ : start;
            if (count > std::numeric_limits<u32>::max() - lba) Finish(5, 0x21);
            else PlayAudio(lba, lba + count);
            break;
        }
        case 0x47: { // PLAY AUDIO MSF
            if (IsSuperDisk()) { Finish(5, 0x20); break; }
            if (!need_media()) break;
            const u32 start = packet_[3] == 0xff && packet_[4] == 0xff && packet_[5] == 0xff
                ? audio_lba_ + kMsfOffset : MsfFrames(packet_.data() + 3);
            const u32 end = MsfFrames(packet_.data() + 6);
            if (start < kMsfOffset || end < kMsfOffset) Finish(5, 0x21);
            else PlayAudio(start - kMsfOffset, end - kMsfOffset);
            break;
        }
        case 0x4b: // PAUSE / RESUME
            if (IsSuperDisk()) { Finish(5, 0x20); break; }
            if (audio_status_ == AudioStatus::Paused || audio_status_ == AudioStatus::Playing) {
                audio_status_ = (packet_[8] & 1U) ? AudioStatus::Playing : AudioStatus::Paused;
                Finish();
            } else Finish(5, 0x2c);
            break;
        case 0x4e: // STOP PLAY/SCAN
            if (IsSuperDisk()) { Finish(5, 0x20); break; }
            StopAudio();
            Finish();
            break;
        case 0x15: case 0x55: { // MODE SELECT (6 / 10)
            if (IsSuperDisk()) { Finish(5, 0x20); break; }
            const u16 size = packet_[0] == 0x15 ? packet_[4] : ReadBe16(packet_.data() + 7);
            if (!(packet_[1] & 0x10U) || (packet_[1] & 1U) || size > data_.size()) {
                Finish(5, 0x24);
            } else {
                data_out_ = true;
                BeginData(size);
            }
            break;
        }
        case 0x1a: case 0x5a: // MODE SENSE (6 / 10)
            if (IsSuperDisk()) ReadFloppyParameters();
            else SenseMode();
            break;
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
            if (IsSuperDisk()) Finish(5, 0x20);
            else Finish();
            break;
        default: Finish(5, 0x20); break;
    }
}

void AtapiDrive::ReadToc() {
    const auto tracks = disc_->Tracks();
    const u8 format = (packet_[2] & 15U) ? (packet_[2] & 15U) : (packet_[9] >> 6U);
    const u8 start = packet_[6];
    if (IsDvd() || format > 2 || (format == 0 && start > tracks.back().number && start != 0xaa) ||
        (format != 0 && start > 1)) {
        Finish(5, 0x24);
        return;
    }

    std::size_t size = 4;
    data_[2] = format == 0 ? tracks.front().number : 1;
    data_[3] = format == 0 ? tracks.back().number : 1;
    if (format == 2) {
        const auto point = [&](u8 index, u8 control) {
            auto* q = data_.data() + size;
            size += 11;
            q[0] = 1;
            q[1] = control;
            q[3] = index;
            return q + 8;
        };
        *point(0xa0, TrackControl(tracks.front().audio)) = tracks.front().number;
        *point(0xa1, TrackControl(tracks.back().audio)) = tracks.back().number;
        WriteMsf(point(0xa2, TrackControl(tracks.back().audio)), disc_->SectorCount() + kMsfOffset);
        for (const auto& track : tracks)
            WriteMsf(point(track.number, TrackControl(track.audio)), track.index_lba + kMsfOffset);
    } else {
        const auto descriptor = [&](u8 number, bool audio, u32 lba) {
            auto* entry = data_.data() + size;
            size += 8;
            entry[1] = TrackControl(audio);
            entry[2] = number;
            if (packet_[1] & 2U) WriteMsf(entry + 5, lba + kMsfOffset);
            else WriteBe32(entry + 4, lba);
        };
        if (format == 1) descriptor(tracks.front().number, tracks.front().audio, tracks.front().index_lba);
        else {
            for (const auto& track : tracks)
                if (track.number >= start) descriptor(track.number, track.audio, track.index_lba);
            descriptor(0xaa, tracks.back().audio, disc_->SectorCount());
        }
    }
    WriteBe16(data_.data(), static_cast<u16>(size - 2));
    BeginData(std::min<std::size_t>(size, ReadBe16(packet_.data() + 7)));
}

void AtapiDrive::ReadSubchannel() {
    if (IsDvd() || ((packet_[2] & 0x40U) && packet_[3] != 1)) {
        Finish(5, 0x24);
        return;
    }
    data_[1] = static_cast<u8>(audio_status_);
    std::size_t size = 4;
    if (packet_[2] & 0x40U) {
        size = 16;
        WriteBe16(data_.data() + 2, 12);
        data_[4] = 1;
        const u32 lba = std::min(audio_lba_, disc_->SectorCount() - 1U);
        const auto& track = *disc_->TrackAt(lba);
        data_[5] = TrackControl(track.audio);
        data_[6] = track.number;
        data_[7] = lba < track.index_lba ? 0 : 1;
        if (packet_[1] & 2U) {
            WriteMsf(data_.data() + 9, lba + kMsfOffset);
            WriteMsf(data_.data() + 13, lba < track.index_lba ? track.index_lba - lba : lba - track.index_lba);
        } else {
            WriteBe32(data_.data() + 8, lba);
            WriteBe32(data_.data() + 12, lba - track.index_lba);
        }
    }
    BeginData(std::min<std::size_t>(size, ReadBe16(packet_.data() + 7)));
}

void AtapiDrive::PlayAudio(u32 start, u32 end) {
    if (end < start || end > disc_->SectorCount()) { Finish(5, 0x21); return; }
    if (start == end) { Finish(); return; }
    const auto* track = disc_->TrackAt(start);
    if (!track || !track->audio) { Finish(5, 0x64); return; }
    audio_lba_ = start;
    audio_end_ = end;
    audio_cursor_ = 0;
    audio_status_ = AudioStatus::Playing;
    Finish();
}

void AtapiDrive::StopAudio(AudioStatus status) {
    audio_status_ = status;
    if (status == AudioStatus::None) audio_lba_ = 0;
    audio_cursor_ = 0;
}

void AtapiDrive::MixAudio(i32& left, i32& right) {
    if (audio_status_ != AudioStatus::Playing) return;
    if (audio_cursor_ == 0 && !disc_->ReadAudioSector(audio_lba_, audio_sector_)) {
        StopAudio(AudioStatus::Error);
        return;
    }
    const i32 cd_left = audio_sector_[audio_cursor_++];
    const i32 cd_right = audio_sector_[audio_cursor_++];
    const auto mix = [&](i32& sample, std::size_t port) {
        const auto select = audio_control_[port] & 3U;
        const i32 sum = ((select & 1U) ? cd_left : 0) + ((select & 2U) ? cd_right : 0);
        sample += sum * audio_control_[port + 1] / 255;
    };
    mix(left, 8);
    mix(right, 10);
    if (audio_cursor_ == audio_sector_.size()) {
        audio_cursor_ = 0;
        if (++audio_lba_ == audio_end_) StopAudio(AudioStatus::Completed);
    }
}

void AtapiDrive::SenseMode() {
    const bool short_header = packet_[0] == 0x1a;
    const u8 page = packet_[2] & 0x3fU;
    const u8 control = packet_[2] >> 6U;
    if ((page != 0x0d && page != 0x0e && page != 0x3f) || packet_[3] != 0 || control == 3) {
        Finish(5, 0x24);
        return;
    }
    std::size_t size = short_header ? 4 : 8;
    if (HasMedia() && !IsDvd()) data_[short_header ? 1 : 2] = 1;
    const auto append = [&](const auto& values) {
        std::copy(values.begin(), values.end(), data_.begin() + static_cast<std::ptrdiff_t>(size));
        size += values.size();
    };
    if (page != 0x0e) {
        constexpr std::array<u8, 8> changeable{0x0d, 6, 0, 0, 0, 0xff, 0xff, 0xff};
        append(control == 1 ? changeable : control == 2 ? kDefaultCdParameters : cd_parameters_);
    }
    if (page != 0x0d) {
        constexpr std::array<u8, 16> changeable{0x0e, 14, 4, 0, 0, 0, 0, 0, 3, 255, 3, 255, 3, 255, 3, 255};
        append(control == 1 ? changeable : control == 2 ? kDefaultAudioControl : audio_control_);
    }
    if (short_header) data_[0] = static_cast<u8>(size - 1);
    else WriteBe16(data_.data(), static_cast<u16>(size - 2));
    const u16 requested = short_header ? packet_[4] : ReadBe16(packet_.data() + 7);
    BeginData(std::min<std::size_t>(size, requested));
}

void AtapiDrive::SelectMode() {
    const bool short_header = packet_[0] == 0x15;
    const std::size_t header_size = short_header ? 4 : 8;
    if (data_size_ < header_size || (short_header ? data_[3] != 0 : ReadBe16(data_.data() + 6) != 0)) {
        Finish(5, 0x26);
        return;
    }
    auto cd = cd_parameters_;
    auto audio = audio_control_;
    for (std::size_t pos = header_size; pos < data_size_;) {
        if (data_size_ - pos < 2) { Finish(5, 0x26); return; }
        const std::size_t size = std::size_t{data_[pos + 1]} + 2;
        if (size > data_size_ - pos) { Finish(5, 0x26); return; }
        const auto begin = data_.data() + pos;
        if (*begin == 0x0d && size == cd.size()) std::copy_n(begin, size, cd.begin());
        else if (*begin == 0x0e && size == audio.size()) std::copy_n(begin, size, audio.begin());
        else { Finish(5, 0x26); return; }
        pos += size;
    }
    cd_parameters_ = cd;
    audio_control_ = audio;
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
        return;
    }
    const std::size_t size = IsSuperDisk() ? kFloppySectorSize :
        raw_read_ ? DiscImage::kRawSectorSize : DiscImage::kSectorSize;
    const auto destination = std::span<u8>(data_).first(size);
    bool read_ok;
    if (IsSuperDisk()) {
        floppy_.clear();
        floppy_.seekg(std::streamoff{read_lba_} * kFloppySectorSize);
        read_ok = static_cast<bool>(floppy_.read(reinterpret_cast<char*>(destination.data()), kFloppySectorSize));
    } else {
        read_ok = raw_read_ ? disc_->ReadRawSector(read_lba_, destination) : disc_->ReadSector(read_lba_, destination);
    }
    if (!read_ok) {
        Finish(3, 0x11); // Unrecovered read error
        return;
    }
    ++read_lba_;
    --read_remaining_;
    BeginData(size);
}

void AtapiDrive::ReadFloppyParameters() {
    const u8 page = packet_[2] & 0x3fU;
    const u8 page_control = packet_[2] >> 6U;
    if ((page != 5 && page != 0x3f) || packet_[3] != 0 || page_control == 3) {
        Finish(5, 0x24);
        return;
    }
    const bool short_header = packet_[0] == 0x1a;
    const std::size_t header = short_header ? 4 : 8;
    const std::size_t size = header + 32;
    if (short_header) data_[0] = static_cast<u8>(size - 1);
    else WriteBe16(data_.data(), static_cast<u16>(size - 2));
    data_[short_header ? 1 : 2] = HasMedia() ? 0x24 : 0x70; // 1.44 MB or no medium
    auto* flexible_disk = data_.data() + header;
    flexible_disk[0] = 5;
    flexible_disk[1] = 30;
    if (page_control != 1) { // Geometry fields cannot be changed with MODE SELECT.
        WriteBe16(flexible_disk + 2, 500); // kbit/s
        flexible_disk[4] = 2;
        flexible_disk[5] = 18;
        WriteBe16(flexible_disk + 6, kFloppySectorSize);
        WriteBe16(flexible_disk + 8, 80);
        WriteBe16(flexible_disk + 28, 300); // rpm
    }
    const u16 requested = short_header ? packet_[4] : ReadBe16(packet_.data() + 7);
    BeginData(std::min<std::size_t>(size, requested));
}

void AtapiDrive::WriteFloppySector() {
    floppy_.clear();
    floppy_.seekp(std::streamoff{read_lba_} * kFloppySectorSize);
    floppy_.write(reinterpret_cast<const char*>(data_.data()), kFloppySectorSize).flush();
    if (!floppy_) {
        Finish(3, 0x0c);
        return;
    }
    ++read_lba_;
    if (--read_remaining_ == 0) Finish();
    else BeginData(kFloppySectorSize);
}

u16 AtapiDrive::ReadData() {
    if (!Selected() || !(status_ & kDataRequest) || accepting_packet_ || data_out_) return 0;
    const auto high = static_cast<u16>(data_[data_position_++] << 8U);
    const u16 low = data_position_ < phase_end_ ? data_[data_position_++] : 0;
    if (data_position_ == phase_end_) {
        if (data_position_ == data_size_) ReadNextSector();
        else NextDataPhase();
    }
    return high | low;
}

void AtapiDrive::WriteData(u16 value) {
    if (!Selected() || !(status_ & kDataRequest)) return;
    if (accepting_packet_) {
        packet_[packet_bytes_++] = static_cast<u8>(value >> 8U);
        packet_[packet_bytes_++] = static_cast<u8>(value);
        if (packet_bytes_ == packet_.size()) ExecutePacket();
    } else if (data_out_) {
        data_[data_position_++] = static_cast<u8>(value >> 8U);
        if (data_position_ < phase_end_) data_[data_position_++] = static_cast<u8>(value);
        if (data_position_ == data_size_) {
            if (IsSuperDisk()) WriteFloppySector();
            else SelectMode();
        } else if (data_position_ == phase_end_) {
            NextDataPhase();
        }
    }
}

}  // namespace m2
