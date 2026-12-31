#pragma once

// FSM_v1.2 archives (mod system phase 2 step 1, docs/mod-system-phase2.md; format: vault references/fsm "Archive
// header", "Node table", "Chunk", "Writing a node table"). The runtime reads the header and the node table of an
// archive (the table chunk stored, method 0, or LZ, method 3), models it as a tree, and writes a new header with a
// stored node table. Pure C++ on byte buffers, so runtime/tests/fsm_writer_tests.cpp checks it against the disc and
// against the Python references programs/ModResearch/r1/fsmw.py and programs/ApfTools/fsm.py.
//
// The writer's rules are the ones the game's walk 802520C0 needs: per directory all files first, then the
// subdirectories in pre-order; a directory node holds the index of its next sibling directory (0 for the last) and
// files + subdirectories as its count; names are zero-terminated and padded to a multiple of 4, and the name offsets
// count the padded names; the header's file and directory counts and tableSize (0x20 + the table) are rewritten.
// Numbers are written in the archive header's byte order.
//
// GameWalk is a port of the walk 802520C0 (the flat list the mount 80252FB0 builds) and GameFind of the lookup
// 80252DD4 (lower-case, character sum, then the string; the first match in list order wins).

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mods::fsm {

inline constexpr uint32_t kDirectoryFlag = 0x10000000u;
inline constexpr size_t kHeaderSize = 0x20;
inline constexpr size_t kChunkHeaderSize = 0x20;
inline constexpr const char* kMagic = "FSM_v1.2";

struct Header {
    bool bigEndian = true;     // +0x00: 1 big-endian, 0 little-endian
    uint8_t byte1 = 0;         // +0x01: not read by the game
    uint16_t align = 0x800;    // +0x02
    uint32_t indexWidth = 1;   // +0x04: 0 u16 name offsets, 1 u32
    uint32_t files = 0;        // +0x10
    uint32_t directories = 0;  // +0x14
    uint32_t tableSize = 0;    // +0x18: the node table chunk with its 0x20-byte header
    uint32_t keyWords = 0;     // +0x1C: key words per file node

    uint64_t Up(uint64_t value) const { return (value + align - 1) & ~static_cast<uint64_t>(align - 1); }
    uint64_t TableStart() const { return Up(kHeaderSize); }
    uint64_t DataStart() const { return TableStart() + Up(tableSize); }
};

// The 0x20-byte header; nothing on a short buffer, another magic or an align that is not a power of two.
std::optional<Header> ParseHeader(const uint8_t* data, size_t size, std::string* error = nullptr);
std::vector<uint8_t> WriteHeader(const Header& header);

// One chunk (0x20-byte header + data) unpacked: method 0 (stored), 3 (LZ, 8 KiB window, 16-bit flag words; node
// tables and 2,295 pack entries) and 7 (zlib; 13,487 pack entries). Method 5 is in the code only and refused.
// `available` is the number of bytes from `chunk` on.
bool UnpackChunk(const uint8_t* chunk, size_t available, std::vector<uint8_t>& out, std::string* error = nullptr);
// The method 3 decoder (8024FB6C -> 80250DC0) on the packed bytes after the chunk header.
bool DecodeMethod3(const uint8_t* packed, size_t size, size_t unpackedSize, bool bigEndian, std::vector<uint8_t>& out,
                   std::string* error = nullptr);
// The method 7 decoder (8024FB6C -> 80254358, inflate 802555E4): a zlib stream (2-byte header, deflate blocks,
// adler-32), the output checked against the adler-32 and the unpacked size. Self-contained (no zlib library), so the
// platform-only test build has it too.
bool DecodeMethod7(const uint8_t* packed, size_t size, size_t unpackedSize, std::vector<uint8_t>& out,
                   std::string* error = nullptr);
// A stored (method 0) chunk of `data`, its header in the given byte order.
std::vector<uint8_t> StoredChunk(const std::vector<uint8_t>& data, bool bigEndian = true);

// A node of the table, in table order.
struct Node {
    bool directory = false;
    uint32_t flags = 0;
    uint32_t a = 0;  // file: block; directory: index of the next sibling directory (0 = none)
    uint32_t b = 0;  // file: size in bytes; directory: files + subdirectories
    std::vector<uint32_t> keys;
    std::string name;  // as stored (upper case on the disc)
};

std::optional<std::vector<Node>> ParseNodes(const std::vector<uint8_t>& table, const Header& header,
                                            std::string* error = nullptr);

struct FileNode {
    std::string name;
    uint32_t flags = 0;
    uint32_t block = 0;
    uint32_t size = 0;
    std::vector<uint32_t> keys;
};

struct DirNode {
    std::string name;  // empty for the root
    uint32_t flags = kDirectoryFlag;
    std::vector<FileNode> files;
    std::vector<std::unique_ptr<DirNode>> dirs;  // pointers, so a directory stays put while the tree grows
};

struct Tree {
    DirNode root;
    uint32_t keyWords = 0;
};

// The tree of a node table in table order: a directory owns the nodes up to its next sibling (or its parent's end).
// The table must follow the writer's rules (files of a directory before its subdirectories), as oga2.apf does.
std::optional<Tree> BuildTree(const std::vector<Node>& nodes, uint32_t keyWords, std::string* error = nullptr);

struct WrittenTable {
    std::vector<uint8_t> bytes;  // the unpacked node table
    uint32_t files = 0;
    uint32_t directories = 0;
};

// The node table of `tree` by the rules above. Fails when a u16 name offset (index width 0) overflows.
std::optional<WrittenTable> WriteNodeTable(const Tree& tree, bool bigEndian, uint32_t indexWidth,
                                           std::string* error = nullptr);

// The node table of `nodes` in the order given (mod system phase 2 step 3: a pack keeps the developer's directory
// nodes after its files, which the pack reader 802527C0 skips): directory nodes as they are (flags, next index, count),
// file nodes with their block, size and `keyWords` key words. Fails when a u16 name offset (index width 0) overflows.
std::optional<WrittenTable> WriteNodeList(const std::vector<Node>& nodes, uint32_t keyWords, bool bigEndian,
                                          uint32_t indexWidth, std::string* error = nullptr);

// Header + stored table chunk, each padded to `align`: the bytes before the data area of a composed archive. The
// header copies `like` (byte order, align, index width, byte 1, key words) with the table's counts and tableSize.
std::vector<uint8_t> WriteHead(const WrittenTable& table, const Header& like);

// ---- the game's view (ports of 802520C0 and 80252DD4) ----

struct ListEntry {
    std::string path;  // lower case, '/' separated, no leading '/'
    uint32_t block = 0;
    uint32_t size = 0;
    uint32_t sum = 0;  // sum of the path's characters
};

struct WalkResult {
    bool ok = false;
    std::string error;
    std::vector<ListEntry> list;  // walk order
    int maxDepth = 0;             // recursion depth of 802520C0 (each level one 0x90-byte frame on the boot stack)
};

WalkResult GameWalk(const std::vector<uint8_t>& table, const Header& header);
const ListEntry* GameFind(const std::vector<ListEntry>& list, std::string_view path);

// Lower-case A-Z only, as the game does.
std::string GameLower(std::string_view text);

}  // namespace mods::fsm
