#pragma once

#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>

#include "m2/machine/machine.h"

namespace m2::frontend {

inline bool LoadYmzRom(Machine& machine, const std::filesystem::path& path) {
    if (path.empty()) return true;
    if (machine.Board().Profile() != HardwareProfile::KonamiArcade) {
        std::cerr << "--ymz-rom requires --profile konami\n";
        return false;
    }
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    constexpr std::streamoff max_size = 16 * 1024 * 1024;
    if (size > 0 && size <= max_size) {
        std::vector<u8> bytes(static_cast<std::size_t>(size));
        file.seekg(0);
        if (file.read(reinterpret_cast<char*>(bytes.data()), size) && machine.LoadYmzRom(bytes)) return true;
    }
    std::cerr << "Invalid YMZ280B ROM (expected 1 byte to 16 MiB): " << path << '\n';
    return false;
}

}  // namespace m2::frontend
