#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "m2/common/types.h"

namespace m2 {

struct BootRomLoadResult {
    bool ok = false;
    std::vector<u8> bytes;
    std::string error;
};

/// Load a 3DO M2 Boot ROM (1 MiB or 2 MiB Flash / MaskROM) from disk.
BootRomLoadResult LoadBootRomFile(const std::filesystem::path& path);

}  // namespace m2
