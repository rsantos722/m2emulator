// Differential test: decoded-handler dispatch must match the reference
// unit-probing dispatcher exactly, for random instructions and random state,
// whether instructions come from the instruction cache or from the bus.
#include "m2/bus/memory_map.h"
#include "m2/common/log.h"
#include "m2/cpu/ppc602.h"

#include <array>
#include <bit>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <string_view>

#define CHECK(c)                                                                                   \
    do {                                                                                           \
        if (!(c)) {                                                                                \
            std::cerr << __LINE__ << ": " #c "\n";                                                 \
            return EXIT_FAILURE;                                                                   \
        }                                                                                          \
    } while (false)

namespace {
using namespace m2;
constexpr u32 kCode = mem::kSdramBase + 0x1000U;
constexpr u32 kData = mem::kSdramBase + 0x10000U;
constexpr u32 kDataSize = 0x10000U;
constexpr u32 kIcacheEnable = 0x8000U;

struct Rng {
    u64 state;
    u32 Next() {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        return static_cast<u32>(state >> 32U);
    }
    u32 Below(u32 n) { return Next() % n; }
};

struct Core {
    AddressBus bus;
    std::unique_ptr<Ppc602> cpu;
    explicit Core(bool predecode) {
        bus.ConfigureRam(mem::kSdram8MiB);
        cpu = std::make_unique<Ppc602>(CpuId::Master, bus);
        cpu->SetPredecodeEnabled(predecode);
    }
    u8 *Ram(u32 address, u32 size) { return bus.SdramPointer(address, size); }
};

bool SameState(const Ppc602State &x, const Ppc602State &y) {
    for (unsigned i = 0; i < 32; ++i)
        if (x.gpr[i] != y.gpr[i] ||
            std::bit_cast<u32>(x.fpr[i]) != std::bit_cast<u32>(y.fpr[i]))
            return false;
    return x.pc == y.pc && x.cr == y.cr && x.lr == y.lr && x.ctr == y.ctr && x.xer == y.xer &&
           x.fpscr == y.fpscr && x.msr == y.msr && x.srr0 == y.srr0 && x.srr1 == y.srr1 &&
           x.dar == y.dar && x.dsisr == y.dsisr && x.sprg == y.sprg && x.sr == y.sr &&
           x.ibat == y.ibat && x.dbat == y.dbat && x.hid0 == y.hid0 && x.dec == y.dec &&
           x.tb == y.tb && x.sdr1 == y.sdr1 && x.ear == y.ear && x.iabr == y.iabr &&
           x.dabr == y.dabr && x.tcr == y.tcr && x.ibr == y.ibr && x.esasrr == y.esasrr &&
           x.sebr == y.sebr && x.ser == y.ser && x.sp == y.sp && x.lt == y.lt &&
           x.mmu == y.mmu && x.decrementer_pending == y.decrementer_pending &&
           x.halted == y.halted && x.external_irq_pending == y.external_irq_pending && x.pvr == y.pvr;
}

u32 RandomRegister(Rng &rng) {
    switch (rng.Below(5)) {
    case 0:
        return rng.Below(64); // Small values and shift counts.
    case 1:
        return kData + rng.Below(kDataSize - 64U); // Aligned or not.
    case 2:
        return kData + (rng.Below(kDataSize / 4U - 16U) * 4U);
    case 3:
        return 0xFFFFFFFFU - rng.Below(64);
    default:
        return rng.Next();
    }
}

// Mostly the primary opcodes with dedicated handlers, plus every other one.
u32 RandomInstruction(Rng &rng) {
    static constexpr std::array<u32, 30> kHot{3,  10, 11, 14, 15, 16, 17, 18, 19, 20,
                                              21, 23, 24, 25, 28, 29, 31, 31, 31, 32,
                                              33, 34, 36, 37, 40, 42, 48, 49, 52, 53};
    const u32 primary = rng.Below(4) == 0 ? rng.Below(64) : kHot[rng.Below(kHot.size())];
    u32 op = (primary << 26U) | (rng.Next() & 0x03FFFFFFU);
    if (primary == 31U || primary == 19U) {
        // Weight the extended opcodes the decoder special-cases.
        static constexpr std::array<u32, 20> kExtended{0,   32,  28,  266, 444, 83,  146,
                                                       598, 596, 628, 339, 467, 16,  528,
                                                       150, 87,  23,  151, 778, 922};
        const u32 xo = rng.Below(2) == 0 ? kExtended[rng.Below(kExtended.size())] : rng.Below(1024);
        op = (op & ~(1023U << 1U)) | (xo << 1U);
    }
    // Keep base registers pointing at data most of the time.
    return op;
}

void Randomize(Rng &rng, Ppc602State &state) {
    for (auto &value : state.gpr) value = RandomRegister(rng);
    for (auto &value : state.fpr) value = std::bit_cast<float>(rng.Next());
    state.cr = rng.Next();
    state.xer = rng.Next() & 0xE000007FU;
    state.lr = rng.Next();
    state.ctr = rng.Below(3) == 0 ? rng.Below(3) : rng.Next();
    state.lt = rng.Next();
    state.sp = rng.Next();
    state.esasrr = rng.Below(16);
    // Supervisor or user, FP available or not, translation mostly off.
    static constexpr std::array<u32, 6> kMsr{0x2000U, 0x2000U, 0x0U,
                                             0x6000U, 0xA000U, 0x2030U};
    state.msr = kMsr[rng.Below(kMsr.size())];
}

void Seed(Core &core, const Ppc602State &state, u32 hid0) {
    auto &target = core.cpu->MutableState();
    target = state;
    target.hid0 = hid0;
}
} // namespace

int main() {
    SetLogLevel(LogLevel::Error);
    SetLogSink([](LogLevel, std::string_view, std::string_view) {});
    Core fast(true), reference(false);
    Rng rng{0x5eed1234abcdULL};
    std::array<u8, kDataSize> data{};

    auto reset_memory = [&](u32 seed) {
        Rng fill{seed};
        for (auto &byte : data) byte = static_cast<u8>(fill.Next());
        std::memcpy(fast.Ram(kData, kDataSize), data.data(), kDataSize);
        std::memcpy(reference.Ram(kData, kDataSize), data.data(), kDataSize);
    };
    auto same_memory = [&]() {
        return std::memcmp(fast.Ram(kData, kDataSize), reference.Ram(kData, kDataSize),
                           kDataSize) == 0;
    };

    // Single instructions fetched from the bus (instruction cache off).
    for (unsigned i = 0; i < 200000U; ++i) {
        if (i % 4096U == 0) reset_memory(i);
        const u32 op = RandomInstruction(rng);
        WriteBe32(fast.Ram(kCode, 4), op);
        WriteBe32(reference.Ram(kCode, 4), op);
        Ppc602State state{};
        Randomize(rng, state);
        state.pc = kCode;
        Seed(fast, state, 0);
        Seed(reference, state, 0);
        fast.cpu->Step();
        reference.cpu->Step();
        if (!SameState(fast.cpu->State(), reference.cpu->State()) || !same_memory()) {
            std::cerr << "mismatch for op 0x" << std::hex << op << '\n';
            return EXIT_FAILURE;
        }
    }

    // Straight-line programs from the instruction cache, run twice so the
    // second pass executes cached handlers. Between runs, rewrite one word:
    // without icbi the cache keeps the stale word (and handler); after icbi
    // the refill must decode the new word.
    for (unsigned program = 0; program < 3000U; ++program) {
        reset_memory(program * 7919U);
        std::array<u32, 16> words{};
        for (auto &word : words) {
            word = RandomInstruction(rng);
            // Branches would leave the block; make them fall through.
            const u32 primary = word >> 26U;
            if (primary == 16U || primary == 18U || primary == 17U ||
                (primary == 19U && ((word >> 1U) & 1023U) != 150U))
                word = 0x60000000U; // nop
        }
        Ppc602State state{};
        Randomize(rng, state);
        for (unsigned pass = 0; pass < 3U; ++pass) {
            if (pass == 1U) {
                const u32 index = rng.Below(words.size());
                words[index] = RandomInstruction(rng) & 0x03FFFFFFU; // primary 0: illegal
                words[index] |= 14U << 26U;                           // addi
            }
            for (unsigned i = 0; i < words.size(); ++i) {
                WriteBe32(fast.Ram(kCode + i * 4U, 4), words[i]);
                WriteBe32(reference.Ram(kCode + i * 4U, 4), words[i]);
            }
            if (pass == 2U) {
                // icbi on both cache blocks of the program.
                for (u32 block = 0; block < 2U; ++block) {
                    for (Core *core : {&fast, &reference}) {
                        auto &s = core->cpu->MutableState();
                        s.gpr[3] = kCode + block * 32U;
                        s.gpr[4] = 0;
                        s.pc = kCode + 0x100U;
                        WriteBe32(core->Ram(kCode + 0x100U, 4), (31U << 26U) | (3U << 16U) |
                                                                    (4U << 11U) | (982U << 1U));
                        core->cpu->Step();
                    }
                }
            }
            state.pc = kCode;
            Seed(fast, state, kIcacheEnable);
            Seed(reference, state, kIcacheEnable);
            for (unsigned step = 0; step < words.size(); ++step) {
                fast.cpu->Step();
                reference.cpu->Step();
                if (!SameState(fast.cpu->State(), reference.cpu->State()) || !same_memory()) {
                    std::cerr << "program " << std::dec << program << " pass " << pass
                              << " step " << step << " op 0x" << std::hex << words[step] << '\n';
                    return EXIT_FAILURE;
                }
                if (fast.cpu->State().pc != kCode + (step + 1U) * 4U) break; // Exception.
            }
            state = fast.cpu->State();
        }
    }
    // Three programs whose blocks share instruction cache sets (two ways), run
    // in rotation: every fill evicts another program's block, whose decoded
    // handlers must not survive into the new block.
    for (unsigned round = 0; round < 500U; ++round) {
        reset_memory(round * 104729U);
        constexpr std::array<u32, 3> kBases{kCode + 0x2000U, kCode + 0x2800U, kCode + 0x3000U};
        std::array<std::array<u32, 8>, 3> programs{};
        for (unsigned which = 0; which < 3U; ++which) {
            for (unsigned i = 0; i < 7U; ++i) {
                // addi/addis/ori/rlwinm/lwz/stw with random fields.
                static constexpr std::array<u32, 6> kSafe{14, 15, 24, 21, 32, 36};
                programs[which][i] =
                    (kSafe[rng.Below(kSafe.size())] << 26U) | (rng.Next() & 0x03FFFFFFU);
            }
            programs[which][7] = 0x48000000U | (0x03FFFFFCU & (0U - 28U)); // b -28: loop
            for (unsigned i = 0; i < 8U; ++i) {
                WriteBe32(fast.Ram(kBases[which] + i * 4U, 4), programs[which][i]);
                WriteBe32(reference.Ram(kBases[which] + i * 4U, 4), programs[which][i]);
            }
        }
        Ppc602State state{};
        Randomize(rng, state);
        state.msr = 0x2000U;
        Seed(fast, state, kIcacheEnable);
        Seed(reference, state, kIcacheEnable);
        for (unsigned visit = 0; visit < 9U; ++visit) {
            const u32 base = kBases[(visit * 2U + round) % 3U];
            for (Core *core : {&fast, &reference}) {
                auto &s = core->cpu->MutableState();
                s.pc = base;
                // Keep every load/store base inside the data window.
                for (unsigned r = 1; r < 32U; ++r)
                    if (s.gpr[r] < kData || s.gpr[r] >= kData + kDataSize - 0x10000U)
                        s.gpr[r] = kData + 0x8000U;
            }
            for (unsigned step = 0; step < 16U; ++step) {
                fast.cpu->Step();
                reference.cpu->Step();
                if (!SameState(fast.cpu->State(), reference.cpu->State()) || !same_memory()) {
                    std::cerr << "eviction round " << std::dec << round << " visit " << visit
                              << " step " << step << '\n';
                    return EXIT_FAILURE;
                }
            }
        }
    }
    // Exercise warm data translations and resident cache hits without debugger
    // state writes between instructions. The reference keeps the general
    // memory dispatcher/accessors. DMA invalidation and flushes make dirty
    // cache contents observable as well as comparing every architectural step.
    const auto dform = [](u32 primary, u32 d, u32 a, u32 immediate) {
        return (primary << 26U) | (d << 21U) | (a << 16U) | (immediate & 0xFFFFU);
    };
    const auto xform = [](u32 xo, u32 d, u32 a, u32 b) {
        return (31U << 26U) | (d << 21U) | (a << 16U) | (b << 11U) | (xo << 1U);
    };
    const std::array<u32, 20> memory_program{
        dform(32, 4, 10, 0), dform(36, 5, 10, 4),
        dform(34, 6, 10, 7), dform(38, 6, 10, 8),
        dform(40, 7, 10, 6), dform(42, 8, 10, 6), dform(44, 7, 10, 10),
        dform(48, 2, 10, 12), dform(52, 2, 10, 16),
        xform(23, 9, 10, 11), xform(151, 9, 10, 11),
        xform(87, 12, 10, 11), xform(407, 12, 10, 11),
        xform(20, 14, 0, 10), // lwarx establishes a reservation
        dform(36, 5, 10, 4),  // a warm cache-hit stw must cancel it
        xform(150, 14, 0, 10) | 1U, // stwcx. must fail
        dform(32, 13, 10, 1), // unaligned access: full byte-wise path
        dform(14, 11, 11, 4), dform(28, 11, 11, 60),
        0x4bffffb4U, // b -76
    };
    for (const u32 attributes : {0U, 2U, 4U, 8U}) {
        for (Core* core : {&fast, &reference}) core->cpu->Reset();
        reset_memory(0x12340000U + attributes);
        for (unsigned i = 0; i < memory_program.size(); ++i)
            for (Core* core : {&fast, &reference})
                WriteBe32(core->Ram(kCode + i * 4U, 4), memory_program[i]);
        Ppc602State state{};
        state.pc = kCode;
        state.msr = 0x2000U;
        state.gpr[5] = 0x89abcdefU;
        state.gpr[10] = kData;
        state.gpr[11] = 28;
        Seed(fast, state, kIcacheEnable | 0x4000U | attributes);
        Seed(reference, state, kIcacheEnable | 0x4000U | attributes);
        for (unsigned step = 0; step < 1024U; ++step) {
            if (step == 400U || step == 800U) {
                for (Core* core : {&fast, &reference}) {
                    core->bus.DmaWrite(kData, 64);
                    core->bus.Write32(kData, step);
                }
            }
            fast.cpu->Step();
            reference.cpu->Step();
            CHECK(SameState(fast.cpu->State(), reference.cpu->State()));
            CHECK(same_memory());
            CHECK(fast.bus.WriteGeneration() == reference.bus.WriteGeneration());
        }
        for (Core* core : {&fast, &reference}) core->bus.DmaRead(kData, kDataSize);
        CHECK(same_memory());
    }

    // Remap the very block being executed through guest mtspr. The next
    // instruction must come from the new physical block even though its
    // effective address is adjacent to the previous decoded cache hit.
    for (Core* core : {&fast, &reference}) {
        core->cpu->Reset();
        constexpr u32 ea = 0x10000000U, first = mem::kSdramBase + 0x20000U;
        constexpr u32 second = mem::kSdramBase + 0x40000U, spr = 529U; // IBAT0L
        WriteBe32(core->Ram(first, 4), dform(14, 4, 4, 1));
        WriteBe32(core->Ram(first + 4U, 4), xform(467, 15, spr & 31U, spr >> 5U));
        WriteBe32(core->Ram(first + 8U, 4), dform(14, 4, 4, 2));
        WriteBe32(core->Ram(second + 8U, 4), dform(14, 4, 4, 8));
        Ppc602State state{};
        state.pc = ea;
        state.msr = 0x20U;
        state.ibat[0] = ea | 2U;
        state.ibat[1] = first | 2U;
        state.gpr[15] = second | 2U;
        Seed(*core, state, kIcacheEnable);
    }
    for (unsigned step = 0; step < 3U; ++step) {
        fast.cpu->Step();
        reference.cpu->Step();
        CHECK(SameState(fast.cpu->State(), reference.cpu->State()));
    }
    CHECK(fast.cpu->State().gpr[4] == 9U);

    // A breakpoint enabled by guest mtspr must still trap on a warm fetch or
    // data-cache hit. These writes intentionally do not invalidate MMU entries.
    for (const bool instruction_breakpoint : {false, true}) {
        for (Core* core : {&fast, &reference}) {
            core->cpu->Reset();
            const u32 spr = instruction_breakpoint ? 1010U : 1013U;
            const u32 mtspr = xform(467, 15, spr & 31U, spr >> 5U);
            const u32 words[]{dform(32, 4, 10, 0), dform(36, 4, 10, 4), mtspr, 0x4bfffff4U};
            for (unsigned i = 0; i < 4U; ++i) WriteBe32(core->Ram(kCode + i * 4U, 4), words[i]);
            Ppc602State state{};
            state.pc = kCode;
            state.gpr[10] = kData;
            state.gpr[15] = instruction_breakpoint ? kCode | 2U : kData | 5U;
            Seed(*core, state, kIcacheEnable | 0x4000U);
        }
        // First pass fills the lines and arms the breakpoint; second pass traps.
        for (unsigned step = 0; step < 5U; ++step) {
            fast.cpu->Step();
            reference.cpu->Step();
            CHECK(SameState(fast.cpu->State(), reference.cpu->State()));
        }
        CHECK(fast.cpu->State().pc == (instruction_breakpoint ? 0x1300U : 0x300U));
    }
    // Variable budgets enter in the middle of lines and stop on either side
    // of a branch. Compare against the unit-probing interpreter after every
    // chunk, including the cache contents made visible by a final DMA read.
    fast.cpu->SetExecutionMode(CpuExecutionMode::Blocks);
    const auto compare_chunk = [&](CycleCount cycles) {
        const auto ran = fast.cpu->RunCycles(cycles);
        for (CycleCount i = 0; i < cycles; ++i) reference.cpu->Step();
        return ran == cycles && SameState(fast.cpu->State(), reference.cpu->State()) &&
               same_memory() && fast.bus.WriteGeneration() == reference.bus.WriteGeneration();
    };
    for (unsigned trial = 0; trial < 512; ++trial) {
        reset_memory(rng.Next());
        Ppc602State state{};
        Randomize(rng, state);
        state.pc = kCode;
        state.msr = 0x2000U;
        state.gpr[10] = kData;
        state.gpr[11] = 28;
        const auto hid = kIcacheEnable | (trial % 2U ? 0x4000U : 0U);
        for (Core* core : {&fast, &reference}) {
            core->cpu->Reset();
            Seed(*core, state, hid);
            for (unsigned i = 0; i < memory_program.size(); ++i)
                WriteBe32(core->Ram(kCode + i * 4U, 4), memory_program[i]);
        }
        for (unsigned chunk = 0; chunk < 12; ++chunk) {
            if (chunk == 6)
                for (Core* core : {&fast, &reference}) core->bus.DmaWrite(kData, 64);
            CHECK(compare_chunk(rng.Below(32)));
        }
        for (Core* core : {&fast, &reference}) core->bus.DmaRead(kData, 64);
        CHECK(same_memory());
    }

    // Rotate three loops through two cache ways. Each refill has a different
    // branch position, so reusing the previous line's plan is observable.
    for (Core* core : {&fast, &reference}) core->cpu->Reset();
    for (unsigned visit = 0; visit < 96; ++visit) {
        const u32 base = kCode + (visit % 3U) * 0x800U;
        const u32 branch = 1U + rng.Below(7);
        Ppc602State state{};
        state.pc = base;
        state.ctr = 2;
        state.msr = 0x2000U;
        for (Core* core : {&fast, &reference}) {
            Seed(*core, state, kIcacheEnable);
            for (unsigned i = 0; i < 8; ++i)
                core->bus.Write32(base + 4U * i, dform(14, 3, 3, i + 1U));
            // bdnz back to the first word, then fall through on pass two.
            core->bus.Write32(base + 4U * branch, 0x42000000U | ((0U - 4U * branch) & 0xfffcU));
        }
        CHECK(compare_chunk(2U * (branch + 1U)));
        CHECK(fast.cpu->State().pc == base + 4U * (branch + 1U));
        CHECK(fast.cpu->State().gpr[3] == branch * (branch + 1U));
    }

    // Rewriting an instruction must preserve the old plan until icbi. Make
    // the replacement a branch so stale boundaries would execute past it.
    for (Core* core : {&fast, &reference}) {
        core->cpu->Reset();
        Ppc602State state{};
        state.pc = kCode;
        state.gpr[4] = kCode;
        Seed(*core, state, kIcacheEnable);
        core->bus.Write32(kCode, 0x60000000U);
        core->bus.Write32(kCode + 4, dform(14, 3, 3, 1));
        core->bus.Write32(kCode + 8, 0x4bfffff8U);
        core->bus.Write32(kCode + 32, xform(982, 0, 0, 4));
        core->bus.Write32(kCode + 36, 0x4bffffdcU);
    }
    CHECK(compare_chunk(6));
    for (Core* core : {&fast, &reference}) core->bus.Write32(kCode + 4, 0x4bfffffcU);
    CHECK(compare_chunk(3));
    CHECK(fast.cpu->State().gpr[3] == 3);
    for (Core* core : {&fast, &reference}) core->cpu->MutableState().pc = kCode + 32;
    CHECK(compare_chunk(10));
    CHECK(fast.cpu->State().gpr[3] == 3 && fast.cpu->State().pc == kCode);

    // A decrementer edge, faulting FP operation and breakpoint must all
    // preempt the following addi at the interpreter's exact cycle.
    for (const u32 vector : {0x900U, 0x800U, 0x1300U, 0xd00U}) {
        for (Core* core : {&fast, &reference}) {
            core->cpu->Reset();
            Ppc602State state{};
            state.pc = kCode;
            if (vector == 0x900U) { state.msr = 0x8000U; state.dec = 1; }
            if (vector == 0x1300U) state.iabr = (kCode + 8U) | 2U;
            if (vector == 0xd00U) state.msr = 0x400U;
            Seed(*core, state, kIcacheEnable);
            core->bus.Write32(kCode, 0x60000000U);
            core->bus.Write32(kCode + 4, dform(14, 3, 3, 1));
            core->bus.Write32(kCode + 8, vector == 0x800U ? 0xec00002aU : dform(14, 3, 3, 2));
            core->bus.Write32(kCode + 12, dform(14, 3, 3, 4));
        }
        CHECK(compare_chunk(vector == 0xd00U ? 1 : 3));
        CHECK(fast.cpu->State().pc == vector);
        CHECK(fast.cpu->State().gpr[3] == (vector == 0xd00U ? 0U : 1U));
    }
    return EXIT_SUCCESS;
}
