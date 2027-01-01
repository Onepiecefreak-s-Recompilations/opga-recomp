#pragma once

// Per-run temp folders for the runtime unit tests. A fixed folder such as %TEMP%/opga_registry_tests is shared by
// every checkout, so two worktrees running ctest at the same time clear and write each other's files. RunTempDir
// names the folder "<stem>-<pid>-<clock>", the same for every call in one process, and removes every folder it named
// when the process exits normally.

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <string>
#include <system_error>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace test {

inline std::filesystem::path RunTempDir(const std::string& stem) {
    struct Cleanup {
        std::vector<std::filesystem::path> paths;
        ~Cleanup() {
            for (const auto& path : paths) {
                std::error_code ec;
                std::filesystem::remove_all(path, ec);
            }
        }
    };
    static Cleanup cleanup;
#ifdef _WIN32
    static const long long pid = _getpid();
#else
    static const long long pid = getpid();
#endif
    static const std::string suffix =
        std::to_string(pid) + "-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const std::filesystem::path path = std::filesystem::temp_directory_path() / (stem + "-" + suffix);
    if (std::find(cleanup.paths.begin(), cleanup.paths.end(), path) == cleanup.paths.end()) cleanup.paths.push_back(path);
    return path;
}

} // namespace test
