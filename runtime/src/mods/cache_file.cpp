// The files of a set's cache (runtime/include/mods/cache_file.h).
#include "mods/cache_file.h"

#include "mods/file_replace.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <sstream>

namespace mods::cache {

namespace fs = std::filesystem;

uint64_t Fnv1a64(const std::vector<uint8_t>& bytes) {
    uint64_t value = 0xcbf29ce484222325ull;
    for (const uint8_t b : bytes) {
        value ^= b;
        value *= 0x100000001b3ull;
    }
    return value;
}

std::string Hex16(uint64_t value) {
    char text[20];
    std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(value));
    return text;
}

std::optional<std::vector<uint8_t>> ReadWhole(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return std::nullopt;
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

bool WriteAtomically(const fs::path& path, const void* data, size_t size) {
    const fs::path temp = fs::path(path).concat(".tmp");
    {
        std::ofstream file(temp, std::ios::binary | std::ios::trunc);
        if (!file) return false;
        file.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
        if (!file) return false;
    }
    std::error_code ec;
    files::RenameOver(temp, path, ec);
    if (ec) {
        fs::remove(temp, ec);
        return false;
    }
    return true;
}

std::string StampText(std::string_view comment1, std::string_view comment2, uint32_t writer, const fs::path& base,
                      uint64_t baseSize, const std::vector<uint8_t>& bytes, std::string_view key) {
    std::error_code timeEc;
    const auto baseTime = fs::last_write_time(base, timeEc);
    std::ostringstream stamp;
    stamp << "# " << comment1 << "\n"
          << "# " << comment2 << "\n"
          << "writer = " << writer << "\n"
          << "base_size = " << baseSize << "\n"
          << "base_time = " << (timeEc ? 0 : static_cast<long long>(baseTime.time_since_epoch().count())) << "\n"
          << key << "_size = " << bytes.size() << "\n"
          << key << "_fnv = \"" << Hex16(Fnv1a64(bytes)) << "\"\n";
    return stamp.str();
}

Stored StoreStamped(const fs::path& path, const fs::path& stampPath, const std::vector<uint8_t>& bytes,
                    const std::string& stampText) {
    const std::optional<std::vector<uint8_t>> oldStamp = ReadWhole(stampPath);
    if (oldStamp && std::string(oldStamp->begin(), oldStamp->end()) == stampText) {
        const auto cached = ReadWhole(path);
        if (cached && *cached == bytes) return Stored::Reused;
    }
    std::error_code dirEc;
    fs::create_directories(path.parent_path(), dirEc);
    if (!dirEc && stampPath.parent_path() != path.parent_path()) fs::create_directories(stampPath.parent_path(), dirEc);
    std::error_code removeEc;
    fs::remove(stampPath, removeEc);  // a file without its stamp is stale
    if (!dirEc && WriteAtomically(path, bytes.data(), bytes.size()) &&
        WriteAtomically(stampPath, stampText.data(), stampText.size())) {
        return Stored::Written;
    }
    return Stored::Failed;
}

std::string Utf8(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

}  // namespace mods::cache
