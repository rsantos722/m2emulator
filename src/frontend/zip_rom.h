#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>
namespace m2::frontend {
// ZIP members are decoded in memory; no archive paths are written to disk.
bool LoadBootRomAsset(const std::filesystem::path&, std::vector<std::uint8_t>& boot,
                      std::vector<std::uint8_t>& ymz, std::string& error);
}
