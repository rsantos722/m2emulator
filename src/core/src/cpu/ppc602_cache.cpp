#include "m2/cpu/ppc602.h"

#include <algorithm>
#include <cstring>

namespace m2 {

// 4 KiB, two-way, physically tagged cache: 64 sets of two 32-byte blocks.
// MEI tracks invalid, exclusive (clean) and modified (dirty) states. WIMG
// controls caching, write-through, global bus transactions and guarded access.

Ppc602::DataCacheLine &Ppc602::AllocateDataCacheLine(u32 pa) {
    auto &set = data_cache_[DataCacheSetIndex(pa)];
    auto &line = set.ways[set.least_recently_used];
    if (line.valid && line.dirty) {
        WriteBackDataCacheLine(line);
    }
    line.tag = pa & ~(kCacheLineBytes - 1U);
    line.valid = true;
    line.dirty = false;
    set.least_recently_used ^= 1U;
    return line;
}

Ppc602::DataCacheLine &Ppc602::FillDataCacheLine(u32 pa, const MemoryAttributes &attributes,
                                                 bool broadcast) {
    const u32 tag = pa & ~(kCacheLineBytes - 1U);
    // A cacheable read miss on a coherent page is a global read-with-intent-to-
    // modify: every other copy is pushed back and invalidated before the fill.
    if (broadcast && attributes.coherent) {
        bus_.SnoopCoherentInvalidate(tag, kCacheLineBytes, id_, false);
    }
    auto &line = AllocateDataCacheLine(pa);
    if (const u8 *ram = bus_.SdramPointer(tag, kCacheLineBytes)) {
        std::memcpy(line.bytes.data(), ram, kCacheLineBytes);
    } else {
        for (unsigned i = 0; i < kCacheLineBytes; i += 4U) {
            WriteBe32(line.bytes.data() + i, bus_.Read32(tag + i, id_));
        }
    }
    return line;
}

void Ppc602::WriteBackDataCacheLine(DataCacheLine &line) {
    if (!line.valid || !line.dirty) {
        return;
    }
    bus_.WriteCacheBlock(line.tag, line.bytes.data(), kCacheLineBytes, id_);
    line.dirty = false;
}

void Ppc602::InvalidateDataCache() {
    for (auto &set : data_cache_) {
        for (auto &line : set.ways) {
            line.valid = false;
            line.dirty = false;
        }
        set.least_recently_used = 0;
    }
}

void Ppc602::SnoopInvalidate(PhysAddr address, u32 size) {
    SnoopDataCache(address, size, true);
}

void Ppc602::SnoopDmaWrite(PhysAddr address, u32 size) {
    SnoopDataCache(address, size, true);
}

void Ppc602::SnoopDmaRead(PhysAddr address, u32 size) {
    SnoopDataCache(address, size, false);
}

template <typename Sets, typename Visit>
bool Ppc602::VisitSnoopLines(Sets& sets, PhysAddr address, u32 size, Visit visit) {
    const u64 first = address & ~(kCacheLineBytes - 1U);
    const u64 end = std::min(u64{address} + size, u64{1} << 32U);
    const auto visit_set = [&](auto& set) {
        for (auto& line : set.ways) {
            if (line.valid && line.tag >= first && line.tag < end && visit(line))
                return true;
        }
        return false;
    };
    // Short transfers visit only their sets. Large DMA transfers inspect the
    // 128 resident tags once, rather than walking megabytes of empty addresses.
    if (end - first < kDataCacheSets * kCacheLineBytes) {
        for (u64 tag = first; tag < end; tag += kCacheLineBytes) {
            if (visit_set(sets[DataCacheSetIndex(static_cast<u32>(tag))]))
                return true;
        }
    } else {
        for (auto& set : sets) {
            if (visit_set(set))
                return true;
        }
    }
    return false;
}

bool Ppc602::DmaSnoopNeeded(PhysAddr address, u32 size, bool write) const {
    return (state_.hid0 & kDataCacheEnable) != 0 && size != 0 &&
           VisitSnoopLines(data_cache_, address, size,
                           [write](const DataCacheLine& line) { return write || line.dirty; });
}

void Ppc602::SnoopDataCache(PhysAddr address, u32 size, bool invalidate) {
    // GBL controls snooping, not the M attribute of the access that filled a
    // line. Disabling DCE suppresses snooping even for resident dirty lines.
    if ((state_.hid0 & kDataCacheEnable) == 0 || size == 0)
        return;
    VisitSnoopLines(data_cache_, address, size, [&](DataCacheLine& line) {
        WriteBackDataCacheLine(line);
        if (invalidate)
            line.valid = false;
        return false;
    });
}

void Ppc602::ExecuteCacheBlockOperation(u32 ea, bool write_back, bool invalidate) {
    // dcbf/dcbst/dcbi are unaffected by HID0[DCE] and ignore the W and I bits;
    // they only require a valid translation and protect the access as a load.
    u32 pa = 0;
    MemoryAttributes attributes;
    if (!Translate(ea, false, false, pa, &attributes)) {
        return;
    }
    DataCacheLine *line = FindDataCacheLine(pa);
    if (line == nullptr) {
        return;
    }
    if (write_back && line->dirty) {
        WriteBackDataCacheLine(*line);
    }
    if (invalidate) {
        line->valid = false;
        line->dirty = false;
    }
}

void Ppc602::ExecuteDcbf(u32 ea) { ExecuteCacheBlockOperation(ea, true, true); }

void Ppc602::ExecuteDcbst(u32 ea) { ExecuteCacheBlockOperation(ea, true, false); }

void Ppc602::ExecuteDcbi(u32 ea) {
    // dcbi discards a modified block without writing it back.
    ExecuteCacheBlockOperation(ea, false, true);
}

void Ppc602::ExecuteDcbz(u32 ea) {
    u32 pa = 0;
    MemoryAttributes attributes;
    if (!Translate(ea, false, true, pa, &attributes, true, true)) {
        return;
    }
    // Table 2-44 classifies dcbz as a user-level cache instruction on the 602
    // (only dcbi is supervisor-level, per Table 2-48).
    // 602 exception priority: cache disabled, then write-through or
    // caching-inhibited pages take an alignment exception.
    if ((state_.hid0 & kDataCacheEnable) == 0 || !attributes.cacheable || attributes.write_through) {
        state_.dar = ea;
        RaiseException(0x600);
        return;
    }
    const u32 tag = pa & ~(kCacheLineBytes - 1U);
    DataCacheLine *line = FindDataCacheLine(pa);
    if (line == nullptr && (state_.hid0 & kDataCacheLock) != 0) {
        state_.dar = ea;
        RaiseException(0x600);
        return;
    }
    // Only successful dcbz operations broadcast ownership acquisition.
    if (attributes.coherent)
        bus_.SnoopCoherentInvalidate(tag, kCacheLineBytes, id_, true);
    if (line == nullptr)
        line = &AllocateDataCacheLine(pa);
    reservation_valid_ = false;
    // dcbz establishes the block without fetching it from memory.
    line->bytes.fill(0);
    line->dirty = true;
}

void Ppc602::ExecuteDcbt(u32 ea) {
    // dcbt/dcbtst are hints: a protection violation or MMU miss is a no-op.
    if ((state_.hid0 & kDataCacheEnable) == 0) {
        return;
    }
    u32 pa = 0;
    MemoryAttributes attributes;
    if (!Translate(ea, false, false, pa, &attributes, false)) {
        return;
    }
    if (!attributes.cacheable || attributes.guarded) {
        return;
    }
    if (FindDataCacheLine(pa) != nullptr || (state_.hid0 & kDataCacheLock) != 0) {
        return;
    }
    FillDataCacheLine(pa, attributes, true);
}

bool Ppc602::CheckDataBreakpoint(u32 ea, bool store) {
    // DABR (SPR 1013) is not implemented by production 602 silicon; it is
    // provided for the SDK debugger's benefit. Layout follows the 604:
    // address[0:28], BT (ignored), DW, DR. A match raises a DSI with a fixed
    // DSISR[DABR] bit before the data access is performed.
    if ((state_.dabr & 0x3U) == 0) {
        return false;
    }
    if (((ea ^ state_.dabr) & 0xFFFFFFF8U) != 0) {
        return false;
    }
    if (store ? (state_.dabr & 0x2U) == 0 : (state_.dabr & 0x1U) == 0) {
        return false;
    }
    state_.dar = ea;
    state_.dsisr = 0x00400000U | (store ? 0x02000000U : 0U);
    RaiseException(0x300);
    return true;
}

} // namespace m2
