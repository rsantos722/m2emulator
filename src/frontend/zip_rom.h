#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>
namespace m2::frontend {
// ZIP members are decoded in memory; no archive paths are written to disk.
bool LoadBootRomAsset(const std::filesystem::path&, std::vector<std::uint8_t>& boot,
                      std::vector<std::uint8_t>& ymz, std::string& error);
// Factory 93C46 EEPROM (128 bytes) and M48T58 timekeeper (8 KiB) images that
// MAME sets ship as NVRAM defaults, for the named set: its folder inside a
// merged parent ZIP, or the root of its own ZIP (an empty set reads the root).
// Either output is left empty when the set lacks a correctly sized member;
// returns false only for an unreadable ZIP.
bool LoadKonamiNvramDefaults(const std::filesystem::path&, const std::string& set,
                             std::vector<std::uint8_t>& eeprom, std::vector<std::uint8_t>& timekeeper);
// Konami NVRAM images open with a game header: "GX636\0\0\0", BCD year, then
// a 3-letter region code at bytes 10-12 the game checks against its own disc
// (a mismatch or blank image shows HARDWARE ERROR). Rewrites that code, and
// the 16-bit header sum at bytes 14-15 when the image carries one. Images
// without a recognisable header are left untouched.
void SetKonamiNvramRegion(std::vector<std::uint8_t>& image, const std::string& region);
}
