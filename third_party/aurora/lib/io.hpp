#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <SDL3/SDL_iostream.h>

namespace aurora::io {

/** Converts a filesystem path to a UTF-8 string. */
std::string fs_path_to_string(const std::filesystem::path& path);

/** Converts a UTF-8 string to a filesystem path. */
std::filesystem::path fs_path_from_string(std::string_view path);

struct StreamDeleter {
  void operator()(SDL_IOStream* stream) const noexcept;
};

using Stream = std::unique_ptr<SDL_IOStream, StreamDeleter>;

Stream open_file(const std::filesystem::path& path, const char* mode);

bool read_exact(SDL_IOStream* stream, void* dst, size_t size) noexcept;
bool write_exact(SDL_IOStream* stream, const void* src, size_t size) noexcept;
bool read_at(SDL_IOStream* stream, uint64_t offset, void* dst, size_t size) noexcept;
bool write_at(SDL_IOStream* stream, uint64_t offset, const void* src, size_t size) noexcept;

std::optional<std::vector<uint8_t>> read_file(const std::filesystem::path& path) noexcept;
bool write_file(const std::filesystem::path& path, std::span<const uint8_t> data) noexcept;
bool create_directories(const std::filesystem::path& path) noexcept;

enum class AtomicFileMode {
  Truncate,
  /** Copies the destination into the temporary file, allowing in-place edits. */
  Preserve,
  /** Copies an existing destination, failing if it can't be opened. */
  UpdateExisting,
};

class AtomicFileWriter {
public:
  AtomicFileWriter() = default;
  ~AtomicFileWriter();

  AtomicFileWriter(AtomicFileWriter&& other) noexcept;
  AtomicFileWriter& operator=(AtomicFileWriter&& other) noexcept;
  AtomicFileWriter(const AtomicFileWriter&) = delete;
  AtomicFileWriter& operator=(const AtomicFileWriter&) = delete;

  [[nodiscard]] SDL_IOStream* get() const noexcept { return m_stream.get(); }
  explicit operator bool() const noexcept { return m_stream != nullptr; }

  /** Flushes, closes, and atomically replaces the destination with the temporary file. */
  bool commit() noexcept;

private:
  friend AtomicFileWriter open_atomic_file(const std::filesystem::path&, AtomicFileMode) noexcept;

  AtomicFileWriter(Stream stream, std::string temporaryPath, std::string targetPath) noexcept;
  void discard() noexcept;

  Stream m_stream;
  std::string m_temporaryPath;
  std::string m_targetPath;
};

AtomicFileWriter open_atomic_file(const std::filesystem::path& path,
                                  AtomicFileMode mode = AtomicFileMode::Truncate) noexcept;

/** A stream over buffer, which must outlive it. Writing past the end fills the gap with zeros. */
Stream open_memory(std::vector<uint8_t>& buffer) noexcept;

/**
 * write_file_atomic() on a thread of its own, for settings written while a game runs: any disk access can take 100 ms and
 * more when the disk is busy. Writes run in order. std::exit waits for them; a way out that skips atexit has to call
 * flush_background_writes(). An error is passed to onError on that thread.
 */
void write_file_in_background(const std::filesystem::path& path, std::vector<uint8_t> data,
                              void (*onError)(const std::string& error));
/** Waits until everything given to write_file_in_background so far is on disk. */
void flush_background_writes();
/**
 * What write_file_in_background was last given for path while that is not on disk yet; std::nullopt when the file is
 * current. Look here before reading a file that is written that way.
 */
std::optional<std::vector<uint8_t>> pending_file(const std::filesystem::path& path);

bool write_file_atomic(const std::filesystem::path& path, std::span<const uint8_t> data) noexcept;

} // namespace aurora::io
