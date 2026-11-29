#include "m2/media/boot_rom.h"

#include <fstream>

#include "m2/bus/memory_map.h"

namespace m2 {

BootRomLoadResult LoadBootRomFile(const std::filesystem::path& path) {
    BootRomLoadResult result;
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        result.error = "Failed to open boot ROM file: " + path.string();
        return result;
    }

    const std::streamoff size = file.tellg();
    if (size <= 0 || static_cast<u64>(size) > mem::kBootRomMaxSize) {
        result.error = "Invalid boot ROM size (expected 1 byte .. 2 MiB): " + path.string();
        return result;
    }

    result.bytes.resize(static_cast<std::size_t>(size));
    file.seekg(0, std::ios::beg);
    if (!file.read(reinterpret_cast<char*>(result.bytes.data()), size)) {
        result.bytes.clear();
        result.error = "Failed while reading boot ROM file: " + path.string();
        return result;
    }

    result.ok = true;
    return result;
}

}  // namespace m2
