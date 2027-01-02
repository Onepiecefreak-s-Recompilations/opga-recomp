#pragma once

// Per-run temp folders for the runtime unit tests. A fixed folder such as %TEMP%/opga_registry_tests is shared by
// every checkout, so two worktrees running ctest at the same time clear and write each other's files. RunTempDir
// names the folder "<stem>-<pid>-<clock>", the same for every call in one process, and removes every folder it named
// when the process exits normally.
//
// RemoveTree removes a test folder without throwing. On Windows a file that another process still holds open (Defender
// or the search indexer scanning what a test just wrote) is only marked for deletion, and until that handle closes
// remove_all of its folder fails with "directory not empty"; the throwing overload then ends the test (P188: 7 of 3,200
// runs of opga_extended_record_tests 16 at a time). RemoveTree retries for up to about a second and then leaves the
// rest to RunTempDir's cleanup at exit, which retries the same way for up to about five seconds a folder (P246: one
// remove_all at exit left opga_script_api_tests-<pid>-<clock> with its main.luau files in %TEMP% under load). Tests
// remove their own folders with RemoveTree too, never with a single remove_all.
//
// TestFolder is one test's own folder, RunTempDir(stem) / test: private to the process and to the test, so neither
// parallel ctest runs nor two tests of one binary share files (P246: a test that defaulted to temp_directory_path()
// itself). It is emptied and created on construction and removed with RemoveTree when it goes out of scope.
//
// Gone tells whether code under test removed a path. A file or folder deleted while a scanner still holds it open is
// delete-pending: it is already deleted for the program, but it stays listed in its folder and a stat of it fails with
// "access denied", so the throwing fs::exists ends the test (P246: posix_stat access denied on a Config.toml.tmp-*
// the writer had just deleted). Gone counts a missing path and a delete-pending one (permission denied) as removed.

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace test {

inline void RemoveTree(const std::filesystem::path& path, int attempts = 100) {
    for (int attempt = 0; attempt < attempts; ++attempt) {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
        if (!ec) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

inline std::filesystem::path RunTempDir(const std::string& stem) {
    struct Cleanup {
        std::vector<std::filesystem::path> paths;
        ~Cleanup() {
            for (const auto& path : paths) RemoveTree(path, 500);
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

inline bool Gone(const std::filesystem::path& path) {
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(path, ec);
    if (status.type() == std::filesystem::file_type::not_found) return true;
    return ec == std::errc::permission_denied;
}

class TestFolder {
public:
    TestFolder(const std::string& stem, const std::string& test) : path_(RunTempDir(stem) / test) {
        RemoveTree(path_);
        std::filesystem::create_directories(path_);
    }
    ~TestFolder() { RemoveTree(path_); }
    TestFolder(const TestFolder&) = delete;
    TestFolder& operator=(const TestFolder&) = delete;
    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};

} // namespace test
