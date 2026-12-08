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
// MAME sets ship as NVRAM defaults. Either output is left empty when the set
// lacks a correctly sized member; returns false only for an unreadable ZIP.
bool LoadKonamiNvramDefaults(const std::filesystem::path&, std::vector<std::uint8_t>& eeprom,
                             std::vector<std::uint8_t>& timekeeper);
}
