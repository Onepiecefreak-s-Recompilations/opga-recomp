#pragma once

// Renaming a freshly written <file>.tmp over <file> (the id map, the mod save store, the cache files). On Windows the
// rename (MoveFileEx with replace) fails with "access denied" while another process holds the target or the temp file
// open without delete sharing, which Defender or the search indexer do for a moment after a file is written; a write
// that replaces a file it wrote a moment before (a second commit, a second id map write) then fails at random (P188:
// opga_registry_tests "a second write replaces the map", once in 20 parallel ctest rounds). RenameOver tries the
// rename again for up to about half a second before it reports the error.

#include <chrono>
#include <filesystem>
#include <system_error>
#include <thread>

namespace mods::files {

inline void RenameOver(const std::filesystem::path& from, const std::filesystem::path& to, std::error_code& ec) {
    for (int attempt = 0;; ++attempt) {
        std::filesystem::rename(from, to, ec);
        if (!ec || attempt >= 50 || !std::filesystem::exists(from)) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

}  // namespace mods::files
