#pragma once

#include "isa/big_endian.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

// GameCube disc model for the DVD HLE (hle/storage/dvd.cpp). Pure functions only, so host tests
// (runtime/tests/dvd_gamecube_tests.cpp) can check them against a synthetic disc.
//
// Every disc offset here is a byte offset. GameCube FST file entries carry byte offsets (GOQEAF sys/fst.bin:
// eventeng.afs at 0x107C4DD8, opening.bnr at 0x570566A0 + 0x1960 = 0x57058000, the end of the disc). GOQEAF's DVDOpen
// (801FF3FC) copies the entry word unchanged into DVDFileInfo.startAddr (+0x30; lwz at 801FF484, stw at 801FF490),
// DVDReadAsyncPrio (801FF860) and DVDReadPrio (801FF950) add the byte offset to it (add r6,r0,r29 at 801FF900) and pass
// the sum to DVDReadAbsAsyncPrio (802018A4), and DVDLowRead's command issue (801FE668) writes offset >> 2 into
// DICMDBUF1, so its offset argument is in bytes too. The drive's word addressing stays inside the DI registers.

namespace DvdFstContract {

struct RegisteredFile {
    std::filesystem::path hostPath;
    std::string dvdPath;
    uint32_t size = 0;
    uint32_t discOffset = 0;  // byte offset on the disc
};

struct IndexedEntry {
    std::filesystem::path hostPath;
    std::string dvdPath;
    uint32_t size = 0;
    uint32_t discOffset = 0;  // byte offset on the disc
    uint32_t parentIndex = 0;
    uint32_t subtreeEnd = 0;
    bool isDirectory = false;
};

struct Image {
    std::vector<IndexedEntry> entries;
    std::map<std::string, int32_t> pathToEntry;
    std::vector<uint8_t> bytes;
};

struct GuestPlacement {
    uint32_t address = 0;
    uint32_t reservedArenaHi = 0;
};

// One file entry of an FST read from the disc (sys/fst.bin).
struct FstFile {
    std::string dvdPath;   // "/movie/oga2op.sfd"
    uint32_t discOffset = 0;  // byte offset
    uint32_t size = 0;
};

inline std::string CanonicalizePath(const std::string& input) {
    std::string path = input;
    std::replace(path.begin(), path.end(), '\\', '/');

    std::vector<std::string> components;
    size_t cursor = 0;
    while (cursor < path.size()) {
        while (cursor < path.size() && path[cursor] == '/') {
            ++cursor;
        }
        const size_t start = cursor;
        while (cursor < path.size() && path[cursor] != '/') {
            ++cursor;
        }
        if (start == cursor) {
            continue;
        }

        std::string component = path.substr(start, cursor - start);
        if (component == ".") {
            continue;
        }
        if (component == "..") {
            if (!components.empty()) {
                components.pop_back();
            }
            continue;
        }
        components.push_back(std::move(component));
    }

    std::string canonical = "/";
    for (size_t i = 0; i < components.size(); ++i) {
        if (i != 0) {
            canonical.push_back('/');
        }
        canonical += components[i];
    }
    return canonical;
}

inline std::string NormalizeLookupPath(const std::string& input) {
    std::string path = CanonicalizePath(input);
    std::transform(path.begin(), path.end(), path.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return path;
}

// Parse a GameCube FST: 12-byte entries (type << 24 | name offset, offset or parent, size or next index) followed by
// the name table. Returns the file entries with their byte offsets; an FST that does not parse gives an empty list.
inline std::vector<FstFile> ParseFst(const std::vector<uint8_t>& data) {
    std::vector<FstFile> files;
    if (data.size() < 12) {
        return files;
    }
    const uint32_t entryCount = BigEndian::Read32(&data[8]);
    if (entryCount == 0 || entryCount > 0x10000) {
        return files;
    }
    const size_t stringBase = static_cast<size_t>(entryCount) * 12;
    if (stringBase >= data.size()) {
        return files;
    }

    struct DirFrame {
        uint32_t endIndex;
        std::string path;
    };
    std::vector<DirFrame> stack;
    stack.push_back({entryCount, std::string()});

    for (uint32_t i = 1; i < entryCount; ++i) {
        while (!stack.empty() && i >= stack.back().endIndex) {
            stack.pop_back();
        }
        if (stack.empty()) {
            break;
        }

        const size_t entryOff = static_cast<size_t>(i) * 12;
        const uint32_t nameWord = BigEndian::Read32(&data[entryOff]);
        const uint32_t nameOffset = nameWord & 0x00FFFFFFu;
        if (stringBase + nameOffset >= data.size()) {
            break;
        }
        const auto nameBegin = data.begin() + static_cast<std::ptrdiff_t>(stringBase + nameOffset);
        const auto nameEnd = std::find(nameBegin, data.end(), uint8_t{0});
        const std::string name(nameBegin, nameEnd);
        const std::string path = stack.back().path + "/" + name;

        if ((nameWord >> 24) != 0) {
            stack.push_back({BigEndian::Read32(&data[entryOff + 8]), path});
            continue;
        }
        files.push_back({path, BigEndian::Read32(&data[entryOff + 4]), BigEndian::Read32(&data[entryOff + 8])});
    }
    return files;
}

namespace Detail {

struct TreeNode {
    std::string name;
    std::map<std::string, std::unique_ptr<TreeNode>> children;
    std::optional<RegisteredFile> file;
};

inline std::vector<std::string> Components(const std::string& canonicalPath) {
    std::vector<std::string> result;
    size_t cursor = canonicalPath == "/" ? canonicalPath.size() : 1;
    while (cursor < canonicalPath.size()) {
        const size_t slash = canonicalPath.find('/', cursor);
        const size_t end = slash == std::string::npos ? canonicalPath.size() : slash;
        result.push_back(canonicalPath.substr(cursor, end - cursor));
        cursor = end + 1;
    }
    return result;
}

inline std::string Lowercase(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

inline uint32_t EmitTree(const TreeNode& directory,
                         uint32_t directoryIndex,
                         const std::string& directoryPath,
                         Image& image,
                         std::vector<std::string>& names) {
    for (const auto& [lookupName, childPointer] : directory.children) {
        (void)lookupName;
        const TreeNode& child = *childPointer;
        const std::string childPath = directoryPath == "/"
            ? "/" + child.name
            : directoryPath + "/" + child.name;
        const uint32_t index = static_cast<uint32_t>(image.entries.size());

        if (!child.children.empty()) {
            if (child.file.has_value()) {
                throw std::runtime_error("DVD FST path is both a file and a directory: " + childPath);
            }
            image.entries.push_back({{}, childPath, 0, 0, directoryIndex, 0, true});
            names.push_back(child.name);
            image.pathToEntry.emplace(NormalizeLookupPath(childPath), static_cast<int32_t>(index));
            image.entries[index].subtreeEnd = EmitTree(child, index, childPath, image, names);
            continue;
        }

        if (!child.file.has_value()) {
            throw std::runtime_error("DVD FST contains an empty implicit node: " + childPath);
        }
        const RegisteredFile& file = *child.file;
        image.entries.push_back({file.hostPath, childPath, file.size, file.discOffset,
                                 directoryIndex, index + 1, false});
        names.push_back(child.name);
        image.pathToEntry.emplace(NormalizeLookupPath(childPath), static_cast<int32_t>(index));
    }
    return static_cast<uint32_t>(image.entries.size());
}

} // namespace Detail

// Build the FST the guest sees. File entries get their byte disc offset in word 1, the GameCube layout.
inline Image BuildImage(const std::vector<RegisteredFile>& registrations) {
    // A path registered more than once keeps its last registration. Collapse those
    // mappings before assigning FST indices so one guest path has one stable entry.
    std::map<std::string, RegisteredFile> filesByPath;
    for (RegisteredFile file : registrations) {
        file.dvdPath = CanonicalizePath(file.dvdPath);
        if (file.dvdPath == "/") {
            throw std::runtime_error("DVD FST cannot register the root as a file");
        }
        filesByPath[NormalizeLookupPath(file.dvdPath)] = std::move(file);
    }

    Detail::TreeNode root;
    for (const auto& [lookupPath, file] : filesByPath) {
        (void)lookupPath;
        Detail::TreeNode* node = &root;
        const std::vector<std::string> components = Detail::Components(file.dvdPath);
        for (const std::string& component : components) {
            const std::string key = Detail::Lowercase(component);
            auto& child = node->children[key];
            if (!child) {
                child = std::make_unique<Detail::TreeNode>();
                child->name = component;
            }
            node = child.get();
        }
        node->name = components.back();
        node->file = file;
    }

    Image image;
    image.entries.push_back({{}, "/", 0, 0, 0, 0, true});
    image.pathToEntry.emplace("/", 0);
    std::vector<std::string> names(1);
    image.entries[0].subtreeEnd = Detail::EmitTree(root, 0, "/", image, names);

    if (image.entries.size() > std::numeric_limits<uint32_t>::max() / 12u) {
        throw std::runtime_error("DVD FST contains too many entries");
    }

    const size_t entriesSize = image.entries.size() * 12u;
    std::vector<uint8_t> stringTable(1, 0);
    std::vector<uint32_t> nameOffsets(image.entries.size(), 0);
    for (size_t i = 1; i < names.size(); ++i) {
        if (stringTable.size() > 0x00FFFFFFu) {
            throw std::runtime_error("DVD FST name table exceeds the 24-bit FST name offset limit");
        }
        nameOffsets[i] = static_cast<uint32_t>(stringTable.size());
        stringTable.insert(stringTable.end(), names[i].begin(), names[i].end());
        stringTable.push_back(0);
    }

    image.bytes.assign(entriesSize + stringTable.size(), 0);
    for (size_t i = 0; i < image.entries.size(); ++i) {
        const IndexedEntry& entry = image.entries[i];
        const uint32_t typeAndName = (entry.isDirectory ? 0x01000000u : 0u) | nameOffsets[i];
        const uint32_t word1 = entry.isDirectory ? entry.parentIndex : entry.discOffset;
        const uint32_t word2 = entry.isDirectory ? entry.subtreeEnd : entry.size;
        BigEndian::Write32(image.bytes.data(), i * 12u + 0u, typeAndName);
        BigEndian::Write32(image.bytes.data(), i * 12u + 4u, word1);
        BigEndian::Write32(image.bytes.data(), i * 12u + 8u, word2);
    }
    std::copy(stringTable.begin(), stringTable.end(), image.bytes.begin() + entriesSize);
    return image;
}

inline std::optional<GuestPlacement> ReserveBelowArena(uint32_t arenaLo,
                                                        uint32_t arenaHi,
                                                        size_t byteCount) {
    constexpr uint32_t kAlignment = 32;
    if (byteCount == 0 || byteCount > std::numeric_limits<uint32_t>::max() || arenaHi <= arenaLo) {
        return std::nullopt;
    }
    const uint32_t size = static_cast<uint32_t>(byteCount);
    if (size > arenaHi - arenaLo) {
        return std::nullopt;
    }
    const uint32_t unaligned = arenaHi - size;
    const uint32_t address = unaligned & ~(kAlignment - 1u);
    if (address < arenaLo || static_cast<uint64_t>(address) + size > arenaHi) {
        return std::nullopt;
    }
    return GuestPlacement{address, address};
}

} // namespace DvdFstContract

namespace DvdDiscContract {

// GameCube disc header (boot.bin, disc bytes 0x000-0x43F). GOQEAF boot.bin: "GOQEAF" at 0x00, disc number and version
// 0 at 0x06/0x07, 0 at 0x18, 0xC2339F3D at 0x1C, DOL offset 0x20300 at 0x420, FST offset
// 0x386000 at 0x424, FST size 0xAA at 0x428.
inline constexpr uint32_t kDiskIdSize = 0x20;  // DVDLowReadDiskID reads 0x20 bytes at disc 0 (801FEB50: DICMDBUF0
                                               // 0xA8000040, DICMDBUF1 0, length 0x20)
inline constexpr uint32_t kGameCubeMagicOffset = 0x1C;
inline constexpr uint32_t kGameCubeMagic = 0xC2339F3Du;
inline constexpr uint32_t kBootBinSize = 0x440;
inline constexpr uint32_t kBi2Offset = 0x440;
inline constexpr uint32_t kBi2Size = 0x2000;
// __OSBootDol (801F8338 / 801F83FC) falls back to the apploader header at disc byte 0x2440.
inline constexpr uint32_t kApploaderOffset = 0x2440;
inline constexpr uint32_t kDolOffsetField = 0x420;
inline constexpr uint32_t kFstOffsetField = 0x424;

// A disc ID for a root without sys/boot.bin: game code, maker, disc 0, version 0, the GameCube magic at 0x1C.
inline std::array<uint8_t, kDiskIdSize> SynthesizeDiskId(uint32_t gameCode, uint16_t makerCode) {
    std::array<uint8_t, kDiskIdSize> id{};
    BigEndian::Write32(id.data(), gameCode);
    BigEndian::Write16(id.data() + 4, makerCode);
    BigEndian::Write32(id.data() + kGameCubeMagicOffset, kGameCubeMagic);
    return id;
}

// Where the extracted sys/ files sit on the disc, from boot.bin. Keys are lower-case disc paths under /sys/.
// Returns nothing when boot.bin is too short to hold the DOL and FST offsets.
inline std::optional<std::map<std::string, uint32_t>> SystemAreaOffsets(const std::vector<uint8_t>& bootBin) {
    if (bootBin.size() < kFstOffsetField + 4) {
        return std::nullopt;
    }
    return std::map<std::string, uint32_t>{
        {"/sys/boot.bin", 0},
        {"/sys/bi2.bin", kBi2Offset},
        {"/sys/apploader.img", kApploaderOffset},
        {"/sys/main.dol", BigEndian::Read32(&bootBin[kDolOffsetField])},
        {"/sys/fst.bin", BigEndian::Read32(&bootBin[kFstOffsetField])},
    };
}

// One file's place on the disc. Bytes [start, start + size) are the file; an empty file still owns the single byte at
// start so a handle to it resolves.
struct Extent {
    uint64_t start = 0;
    uint32_t size = 0;
    int32_t entryIndex = -1;

    uint64_t DataEnd() const { return start + size; }
    uint64_t ResolveEnd() const { return start + std::max<uint32_t>(size, 1u); }
};

inline void SortExtents(std::vector<Extent>& extents) {
    std::sort(extents.begin(), extents.end(),
              [](const Extent& a, const Extent& b) { return a.start < b.start; });
}

// First pair of overlapping extents in a sorted list (the second one's index), or nothing.
inline std::optional<size_t> FindOverlap(const std::vector<Extent>& sorted) {
    for (size_t i = 1; i < sorted.size(); ++i) {
        if (sorted[i].start < sorted[i - 1].ResolveEnd()) {
            return i;
        }
    }
    return std::nullopt;
}

// The extent whose resolve range holds `offset` in a sorted, non-overlapping list.
inline const Extent* FindExtent(const std::vector<Extent>& sorted, uint64_t offset) {
    auto it = std::upper_bound(sorted.begin(), sorted.end(), offset,
                               [](uint64_t value, const Extent& extent) { return value < extent.start; });
    if (it == sorted.begin()) {
        return nullptr;
    }
    --it;
    return offset < it->ResolveEnd() ? &(*it) : nullptr;
}

// One piece of a disc read: `length` bytes from the file of `entryIndex` at `fileOffset`, or zeros (entryIndex -1)
// where no file lies on the disc.
struct Segment {
    int32_t entryIndex = -1;
    uint32_t fileOffset = 0;
    uint32_t length = 0;
};

// End of the disc as the extents describe it (one past the last byte any file owns).
inline uint64_t DiscEnd(const std::vector<Extent>& extents) {
    uint64_t end = 0;
    for (const Extent& extent : extents) {
        end = std::max(end, extent.ResolveEnd());
    }
    return end;
}

// Split a drive read of [offset, offset + length) into file pieces and zero gaps, the way the drive returns whatever
// is on the disc: a read that runs past a file's end continues into the padding and the next file. Callers round
// lengths up to 32 bytes (DVDReadAsyncPrio allows offset + length < fileLength + 0x20, cmplw at 801FF8C0; CRI's
// gcCiReqRd at 802B5A0C and 80299C4C pass (n + 0x1F) & ~0x1F). Which starts are acceptable is the caller's rule.
inline std::vector<Segment> PlanRead(const std::vector<Extent>& sorted, uint64_t offset, uint32_t length) {
    std::vector<Segment> segments;
    const uint64_t end = offset + length;
    uint64_t position = offset;
    while (position < end) {
        auto next = std::upper_bound(sorted.begin(), sorted.end(), position,
                                     [](uint64_t value, const Extent& extent) { return value < extent.start; });
        if (next != sorted.begin()) {
            const Extent& holder = *(next - 1);
            if (position < holder.DataEnd()) {
                const uint64_t take = std::min(end, holder.DataEnd()) - position;
                segments.push_back({holder.entryIndex, static_cast<uint32_t>(position - holder.start),
                                    static_cast<uint32_t>(take)});
                position += take;
                continue;
            }
        }
        const uint64_t gapEnd = next == sorted.end() ? end : std::min(end, next->start);
        const uint32_t gap = static_cast<uint32_t>(gapEnd - position);
        if (!segments.empty() && segments.back().entryIndex < 0) {
            segments.back().length += gap;
        } else {
            segments.push_back({-1, 0, gap});
        }
        position = gapEnd;
    }
    return segments;
}

} // namespace DvdDiscContract

namespace DvdReadContract {

inline constexpr int32_t kInterruptTransferComplete = 1;
inline constexpr int32_t kInterruptDriveError = 2;

struct LowReadCompletion {
    int32_t returnValue;
    int32_t callbackResult;
};

inline constexpr LowReadCompletion CompletionFor(bool succeeded) noexcept {
    return succeeded ? LowReadCompletion{1, kInterruptTransferComplete}
                     : LowReadCompletion{0, kInterruptDriveError};
}

enum class HostReadFailure : uint8_t {
    None,
    MissingFile,
    BadOffset,
    ShortRead,
};

inline constexpr const char* Describe(HostReadFailure failure) noexcept {
    switch (failure) {
    case HostReadFailure::None:
        return "no error";
    case HostReadFailure::MissingFile:
        return "host file is missing or cannot be opened";
    case HostReadFailure::BadOffset:
        return "read offset is outside the host file";
    case HostReadFailure::ShortRead:
        return "host file did not contain the complete requested range";
    }
    return "unknown host read error";
}

// Read into private storage first and publish it only after the complete host
// range has been obtained. Callers can therefore leave a guest DMA destination
// untouched for every failure, including a host file truncated after indexing.
inline bool ReadExact(const std::filesystem::path& hostPath,
                      uint64_t offset,
                      uint32_t length,
                      std::vector<uint8_t>& destination,
                      HostReadFailure& failure) {
    failure = HostReadFailure::None;

    std::ifstream file(hostPath, std::ios::binary);
    if (!file.is_open()) {
        failure = HostReadFailure::MissingFile;
        return false;
    }

    file.seekg(0, std::ios::end);
    const std::streamoff fileSize = file.tellg();
    if (fileSize < 0 ||
        offset > static_cast<uint64_t>(std::numeric_limits<std::streamoff>::max()) ||
        offset >= static_cast<uint64_t>(fileSize)) {
        failure = HostReadFailure::BadOffset;
        return false;
    }

    const uint64_t remaining = static_cast<uint64_t>(fileSize) - offset;
    if (static_cast<uint64_t>(length) > remaining) {
        failure = HostReadFailure::ShortRead;
        return false;
    }

    std::vector<uint8_t> staged(length);
    file.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    if (!file) {
        failure = HostReadFailure::BadOffset;
        return false;
    }

    if (length != 0) {
        file.read(reinterpret_cast<char*>(staged.data()),
                  static_cast<std::streamsize>(length));
        if (file.gcount() != static_cast<std::streamsize>(length)) {
            failure = HostReadFailure::ShortRead;
            return false;
        }
    }

    destination = std::move(staged);
    return true;
}

} // namespace DvdReadContract
