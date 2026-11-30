#pragma once

#include "m2/common/types.h"

namespace m2::mem {

// Bulldog ASIC (BDA) physical register blocks (derived from Portfolio OS bda.h)
constexpr PhysAddr kBdaBase = 0x00000000U;
constexpr PhysAddr kBdaEnd = 0x000FFFFFU;

constexpr PhysAddr kBdaPctlBase = 0x00010000U;  // PowerBus Controller (interrupts, errors)
constexpr PhysAddr kBdaMctlBase = 0x00020000U;  // Memory Controller (MConfig, MRef/GPIO)
constexpr PhysAddr kBdaVduBase = 0x00030000U;   // Video Display Unit (VDL, VINT0/1)
constexpr PhysAddr kBdaTeBase = 0x00040000U;    // Triangle Engine (SE/EW/TX/DB, TRAM, PIPRAM)
constexpr PhysAddr kBdaCelBase = 0x00050000U;   // Legacy Opera-compatible Cel Engine
constexpr PhysAddr kBdaDsppBase = 0x00060000U;  // DSPP Audio Processor
constexpr PhysAddr kBdaCpBase = 0x00070000U;    // Control Port (serial gamepad/peripheral DMA)
constexpr PhysAddr kBdaMpegBase = 0x00080000U;  // Hardware MPEG-1 Video/Audio Unit

// PowerBus expansion slots (PBUSADDR(slot) = slot << 24)
constexpr PhysAddr kBridgitBase = 0x03000000U;  // Bridgit debug/host bridge (PowerBus slot 3)
constexpr PhysAddr kBridgitSize = 0x01000000U;
constexpr PhysAddr kCdeBase = 0x04000000U;  // Custom Device Engine (CDE / CDE2, PowerBus slot 4)
constexpr PhysAddr kCdeSize = 0x01000000U;

// Multiprocessor identification register
constexpr PhysAddr kWhoAmIBase = 0x10000000U;
constexpr u32 kWhoAmIMaster = 0x00000000U;
constexpr u32 kWhoAmISlave = 0x80000000U;
constexpr u32 kWhoAmISingleCpu = 0xFFFFFFFFU;

// BioBus Slot 0 / Boot ROM (and PowerPC 602 reset vector mirror at 0xFFF00100)
constexpr PhysAddr kBootRomBase = 0x20000000U;
constexpr PhysAddr kBootRomMaxSize = 0x00200000U;  // Up to 2 MiB (16 Mbit MaskROM / Flash)
constexpr PhysAddr kResetVectorMirrorBase = 0xFFF00000U;
constexpr PhysAddr kPpcResetVector = 0xFFF00100U;

// BioBus / Board-specific expansion space (Konami JAMMA/EEPROM/ATAPI, Kiosk I/O, Visa/PCMCIA)
constexpr PhysAddr kBioBusExpansionBase = 0x30000000U;
constexpr PhysAddr kBioBusExpansionEnd = 0x3FFFFFFFU;

constexpr PhysAddr kBattClockBase = 0x3d000000U;  // Splitter Jr., BioBus slot 7
constexpr PhysAddr kBattClockSize = 4U;

// Unified Main SDRAM (8 MiB on consumer/arcade, 16 MiB on devkits/kiosks)
constexpr PhysAddr kSdramBase = 0x40000000U;
constexpr u32 kSdram8MiB = 8U * 1024U * 1024U;
constexpr u32 kSdram16MiB = 16U * 1024U * 1024U;

}  // namespace m2::mem
