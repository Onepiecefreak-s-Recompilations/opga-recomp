// FSM_v1.2 header and node table: read, model, write (runtime/include/mods/fsm_writer.h; vault references/fsm).
#include "mods/fsm_writer.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>

namespace mods::fsm {
namespace {

void FsmSetError(std::string* error, std::string text) {
    if (error) *error = std::move(text);
}

uint32_t FsmRead32(const uint8_t* p, bool bigEndian) {
    return bigEndian ? (uint32_t{p[0]} << 24) | (uint32_t{p[1]} << 16) | (uint32_t{p[2]} << 8) | p[3]
                     : (uint32_t{p[3]} << 24) | (uint32_t{p[2]} << 16) | (uint32_t{p[1]} << 8) | p[0];
}

uint16_t FsmRead16(const uint8_t* p, bool bigEndian) {
    return static_cast<uint16_t>(bigEndian ? (p[0] << 8) | p[1] : (p[1] << 8) | p[0]);
}

void FsmPut32(std::vector<uint8_t>& out, uint32_t value, bool bigEndian) {
    for (int i = 0; i < 4; ++i) {
        const int shift = bigEndian ? 24 - 8 * i : 8 * i;
        out.push_back(static_cast<uint8_t>(value >> shift));
    }
}

void FsmPut16(std::vector<uint8_t>& out, uint16_t value, bool bigEndian) {
    out.push_back(static_cast<uint8_t>(bigEndian ? value >> 8 : value));
    out.push_back(static_cast<uint8_t>(bigEndian ? value : value >> 8));
}

void FsmPadTo(std::vector<uint8_t>& out, size_t multiple) {
    while (out.size() % multiple != 0) out.push_back(0);
}

size_t FsmPaddedNameSize(const std::string& name) { return (name.size() + 1 + 3) & ~size_t{3}; }

std::string FsmHex(uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llX", static_cast<unsigned long long>(value));
    return text;
}

}  // namespace

std::string GameLower(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 0x20);
    }
    return out;
}

std::optional<Header> ParseHeader(const uint8_t* data, size_t size, std::string* error) {
    if (size < kHeaderSize) {
        FsmSetError(error, "shorter than the 0x20-byte FSM header");
        return std::nullopt;
    }
    if (std::memcmp(data + 8, kMagic, 8) != 0) {
        FsmSetError(error, "no FSM_v1.2 magic at +0x08");
        return std::nullopt;
    }
    Header header;
    header.bigEndian = data[0] != 0;
    header.byte1 = data[1];
    header.align = FsmRead16(data + 2, header.bigEndian);
    header.indexWidth = FsmRead32(data + 4, header.bigEndian);
    header.files = FsmRead32(data + 0x10, header.bigEndian);
    header.directories = FsmRead32(data + 0x14, header.bigEndian);
    header.tableSize = FsmRead32(data + 0x18, header.bigEndian);
    header.keyWords = FsmRead32(data + 0x1C, header.bigEndian);
    if (header.align == 0 || (header.align & (header.align - 1)) != 0) {
        FsmSetError(error, "align " + FsmHex(header.align) + " is not a power of two");
        return std::nullopt;
    }
    if (header.tableSize < kChunkHeaderSize) {
        FsmSetError(error, "tableSize " + FsmHex(header.tableSize) + " is below the chunk header");
        return std::nullopt;
    }
    return header;
}

std::vector<uint8_t> WriteHeader(const Header& header) {
    std::vector<uint8_t> out;
    out.reserve(kHeaderSize);
    out.push_back(header.bigEndian ? 1 : 0);
    out.push_back(header.byte1);
    FsmPut16(out, header.align, header.bigEndian);
    FsmPut32(out, header.indexWidth, header.bigEndian);
    out.insert(out.end(), kMagic, kMagic + 8);
    FsmPut32(out, header.files, header.bigEndian);
    FsmPut32(out, header.directories, header.bigEndian);
    FsmPut32(out, header.tableSize, header.bigEndian);
    FsmPut32(out, header.keyWords, header.bigEndian);
    return out;
}

bool DecodeMethod3(const uint8_t* packed, size_t size, size_t unpackedSize, bool bigEndian, std::vector<uint8_t>& out,
                   std::string* error) {
    // The game's ring buffer is 8 KiB of zeros at the start: a copy reaching before the output reads zeros.
    constexpr size_t kWindow = 0x2000;
    std::vector<uint8_t> o(kWindow, 0);
    o.reserve(kWindow + unpackedSize);
    size_t p = 0;
    uint32_t flags = 0;
    int left = 0;
    bool flagsMissing = false;  // the next flag word lies past the input (fine if no bit is needed any more)
    const auto readFlags = [&]() {
        if (p + 2 > size) {
            flagsMissing = true;
            return;
        }
        flags = bigEndian ? (uint32_t{packed[p]} << 8) | packed[p + 1] : (uint32_t{packed[p + 1]} << 8) | packed[p];
        p += 2;
        left = 16;
    };
    bool truncated = false;
    const auto bit = [&]() -> uint32_t {
        if (flagsMissing) {
            truncated = true;
            return 0;
        }
        const uint32_t r = flags & 1u;
        flags >>= 1;
        if (--left == 0) readFlags();  // the next flag word is read before any data byte of this command
        return r;
    };
    const auto byte = [&]() -> uint32_t {
        if (p >= size) {
            truncated = true;
            return 0;
        }
        return packed[p++];
    };
    const auto copy = [&](uint32_t distance, uint32_t length) {
        if (distance == 0) distance = kWindow;
        for (uint32_t i = 0; i < length; ++i) {
            const size_t at = o.size() - distance;  // never below 0: the window prefix is kWindow long
            o.push_back(o[at]);
        }
    };
    readFlags();
    if (flagsMissing) {
        FsmSetError(error, "method 3: no flag word");
        return false;
    }
    const size_t limit = kWindow + unpackedSize;
    for (;;) {
        if (o.size() > limit) {
            FsmSetError(error, "method 3: more data than the unpacked size " + FsmHex(unpackedSize));
            return false;
        }
        if (bit()) {
            o.push_back(static_cast<uint8_t>(byte()));
        } else if (bit()) {
            const uint32_t a = byte();
            const uint32_t b = byte();
            const uint32_t distance = a + ((b & 0xF8u) << 5);
            uint32_t length = (b & 7u) + 2;
            if ((b & 7u) == 0) {
                const uint32_t x = byte();
                if (truncated) break;
                if (x == 0) break;     // end of data
                if (x == 1) continue;  // no copy
                length = x + 1;
            }
            copy(distance, length);
        } else {
            uint32_t length = bit() * 2;
            length += bit();
            length += 2;
            copy(byte(), length);
        }
        if (truncated) break;
    }
    if (truncated) {
        FsmSetError(error, "method 3: the packed data ends inside a command");
        return false;
    }
    if (o.size() != limit) {
        FsmSetError(error, "method 3: " + FsmHex(o.size() - kWindow) + " bytes unpacked, the header says " +
                            FsmHex(unpackedSize));
        return false;
    }
    out.assign(o.begin() + kWindow, o.end());
    return true;
}

bool UnpackChunk(const uint8_t* chunk, size_t available, std::vector<uint8_t>& out, std::string* error) {
    if (available < kChunkHeaderSize) {
        FsmSetError(error, "shorter than a chunk header");
        return false;
    }
    const bool bigEndian = chunk[0] != 0;
    const uint8_t method = chunk[1];
    const uint32_t unpacked = FsmRead32(chunk + 4, bigEndian);
    const uint32_t packed = FsmRead32(chunk + 8, bigEndian);
    const uint8_t* data = chunk + kChunkHeaderSize;
    const size_t left = available - kChunkHeaderSize;
    switch (method) {
    case 0:
        if (packed < 1 || unpacked > left) {
            FsmSetError(error, "stored chunk: " + FsmHex(unpacked) + " bytes, " + FsmHex(left) + " available");
            return false;
        }
        out.assign(data, data + unpacked);
        return true;
    case 3:
        return DecodeMethod3(data, std::min<size_t>(left, packed), unpacked, bigEndian, out, error);
    default:
        FsmSetError(error, "chunk method " + std::to_string(method) + " (only 0 and 3 are read)");
        return false;
    }
}

std::vector<uint8_t> StoredChunk(const std::vector<uint8_t>& data, bool bigEndian) {
    std::vector<uint8_t> out;
    out.reserve(kChunkHeaderSize + data.size());
    out.push_back(bigEndian ? 1 : 0);
    out.push_back(0);                // method 0
    FsmPut16(out, 0x0012, bigEndian);   // not read by the game
    FsmPut32(out, static_cast<uint32_t>(data.size()), bigEndian);
    FsmPut32(out, static_cast<uint32_t>(data.size()), bigEndian);
    out.resize(kChunkHeaderSize, 0);
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

std::optional<std::vector<Node>> ParseNodes(const std::vector<uint8_t>& table, const Header& header,
                                            std::string* error) {
    const uint64_t count = uint64_t{header.files} + header.directories;
    const size_t width = header.indexWidth ? 4 : 2;
    if (count == 0 || count * width > table.size()) {
        FsmSetError(error, "node table too short for " + std::to_string(count) + " nodes");
        return std::nullopt;
    }
    const size_t base = (static_cast<size_t>(count) * width + 3) & ~size_t{3};
    std::vector<Node> nodes;
    nodes.reserve(static_cast<size_t>(count));
    uint64_t keysBefore = 0;
    for (size_t i = 0; i < count; ++i) {
        const uint32_t offset = width == 4 ? FsmRead32(table.data() + i * 4, header.bigEndian)
                                           : FsmRead16(table.data() + i * 2, header.bigEndian);
        const uint64_t q = base + uint64_t{offset} + 12 * uint64_t{i} + 4 * keysBefore;
        if (q + 12 > table.size()) {
            FsmSetError(error, "node " + std::to_string(i) + " lies past the table");
            return std::nullopt;
        }
        Node node;
        node.flags = FsmRead32(table.data() + q, header.bigEndian);
        node.a = FsmRead32(table.data() + q + 4, header.bigEndian);
        node.b = FsmRead32(table.data() + q + 8, header.bigEndian);
        node.directory = (node.flags & kDirectoryFlag) != 0;
        uint64_t s = q + 12;
        if (!node.directory) {
            if (s + 4 * uint64_t{header.keyWords} > table.size()) {
                FsmSetError(error, "node " + std::to_string(i) + ": key words past the table");
                return std::nullopt;
            }
            for (uint32_t k = 0; k < header.keyWords; ++k) node.keys.push_back(FsmRead32(table.data() + s + 4 * k, header.bigEndian));
            s += 4 * uint64_t{header.keyWords};
            keysBefore += header.keyWords;
        }
        uint64_t e = s;
        while (e < table.size() && table[e] != 0) ++e;
        if (e >= table.size()) {
            FsmSetError(error, "node " + std::to_string(i) + ": name without its zero");
            return std::nullopt;
        }
        node.name.assign(reinterpret_cast<const char*>(table.data() + s), static_cast<size_t>(e - s));
        nodes.push_back(std::move(node));
    }
    return nodes;
}

std::optional<Tree> BuildTree(const std::vector<Node>& nodes, uint32_t keyWords, std::string* error) {
    if (nodes.empty() || !nodes[0].directory) {
        FsmSetError(error, "node 0 is not the root directory");
        return std::nullopt;
    }
    if (nodes[0].a != 0) {
        FsmSetError(error, "the root directory has a next sibling");
        return std::nullopt;
    }
    Tree tree;
    tree.keyWords = keyWords;
    tree.root.name = nodes[0].name;
    tree.root.flags = nodes[0].flags;
    std::string failure;
    const std::function<bool(DirNode&, size_t, size_t)> parse = [&](DirNode& dir, size_t i, size_t end) -> bool {
        while (i < end) {
            const Node& node = nodes[i];
            if (node.directory) {
                const size_t next = node.a ? node.a : end;
                if (next <= i || next > end) {
                    failure = "directory node " + std::to_string(i) + " has next sibling " + std::to_string(node.a) +
                              " outside its parent";
                    return false;
                }
                auto child = std::make_unique<DirNode>();
                child->name = node.name;
                child->flags = node.flags;
                if (!parse(*child, i + 1, next)) return false;
                dir.dirs.push_back(std::move(child));
                i = next;
            } else {
                if (!dir.dirs.empty()) {
                    failure = "file node " + std::to_string(i) + " follows a subdirectory of its directory";
                    return false;
                }
                dir.files.push_back({node.name, node.flags, node.a, node.b, node.keys});
                ++i;
            }
        }
        return true;
    };
    if (!parse(tree.root, 1, nodes.size())) {
        FsmSetError(error, failure);
        return std::nullopt;
    }
    return tree;
}

std::optional<WrittenTable> WriteNodeTable(const Tree& tree, bool bigEndian, uint32_t indexWidth, std::string* error) {
    struct Out {
        const DirNode* dir = nullptr;
        const FileNode* file = nullptr;
        uint32_t next = 0;
    };
    std::vector<Out> order;
    const std::function<size_t(const DirNode&)> emit = [&](const DirNode& dir) -> size_t {
        const size_t index = order.size();
        order.push_back({&dir, nullptr, 0});
        for (const FileNode& file : dir.files) order.push_back({nullptr, &file, 0});
        size_t previous = SIZE_MAX;
        for (const auto& child : dir.dirs) {
            const size_t at = emit(*child);
            if (previous != SIZE_MAX) order[previous].next = static_cast<uint32_t>(at);
            previous = at;
        }
        return index;
    };
    emit(tree.root);

    WrittenTable table;
    const size_t width = indexWidth ? 4 : 2;
    std::vector<uint8_t> offsets;
    std::vector<uint8_t> body;
    uint64_t names = 0;
    for (const Out& node : order) {
        if (width == 2 && names > 0xFFFF) {
            FsmSetError(error, "the names pass the 0xFFFF of a u16 name offset");
            return std::nullopt;
        }
        if (width == 4) {
            FsmPut32(offsets, static_cast<uint32_t>(names), bigEndian);
        } else {
            FsmPut16(offsets, static_cast<uint16_t>(names), bigEndian);
        }
        const std::string& name = node.dir ? node.dir->name : node.file->name;
        if (node.dir) {
            FsmPut32(body, node.dir->flags | kDirectoryFlag, bigEndian);
            FsmPut32(body, node.next, bigEndian);
            FsmPut32(body, static_cast<uint32_t>(node.dir->files.size() + node.dir->dirs.size()), bigEndian);
            ++table.directories;
        } else {
            FsmPut32(body, node.file->flags & ~kDirectoryFlag, bigEndian);
            FsmPut32(body, node.file->block, bigEndian);
            FsmPut32(body, node.file->size, bigEndian);
            for (uint32_t k = 0; k < tree.keyWords; ++k) {
                FsmPut32(body, k < node.file->keys.size() ? node.file->keys[k] : 0, bigEndian);
            }
            ++table.files;
        }
        body.insert(body.end(), name.begin(), name.end());
        body.push_back(0);
        FsmPadTo(body, 4);
        names += FsmPaddedNameSize(name);
    }
    FsmPadTo(offsets, 4);
    table.bytes = std::move(offsets);
    table.bytes.insert(table.bytes.end(), body.begin(), body.end());
    return table;
}

std::vector<uint8_t> WriteHead(const WrittenTable& table, const Header& like) {
    Header header = like;
    header.files = table.files;
    header.directories = table.directories;
    header.tableSize = static_cast<uint32_t>(kChunkHeaderSize + table.bytes.size());
    std::vector<uint8_t> head = WriteHeader(header);
    head.resize(static_cast<size_t>(header.TableStart()), 0);
    const std::vector<uint8_t> chunk = StoredChunk(table.bytes, header.bigEndian);
    head.insert(head.end(), chunk.begin(), chunk.end());
    FsmPadTo(head, header.align);
    return head;
}

WalkResult GameWalk(const std::vector<uint8_t>& table, const Header& header) {
    WalkResult result;
    const uint64_t count = uint64_t{header.files} + header.directories;
    const size_t width = header.indexWidth ? 4 : 2;
    if (count == 0 || count * width > table.size()) {
        result.error = "node table too short for " + std::to_string(count) + " nodes";
        return result;
    }
    const uint64_t base = (count * width + 3) & ~uint64_t{3};
    // Node starts, in table order: the key words of the earlier file nodes count (0 in oga2.apf).
    std::vector<uint64_t> starts(static_cast<size_t>(count), UINT64_MAX);
    for (uint64_t i = 0, keysBefore = 0; i < count; ++i) {
        const uint32_t offset = width == 4 ? FsmRead32(table.data() + i * 4, header.bigEndian)
                                           : FsmRead16(table.data() + i * 2, header.bigEndian);
        const uint64_t q = base + offset + 12 * i + 4 * keysBefore;
        if (q + 12 > table.size()) break;
        starts[static_cast<size_t>(i)] = q;
        if ((FsmRead32(table.data() + q, header.bigEndian) & kDirectoryFlag) == 0) keysBefore += header.keyWords;
    }
    std::string prefix;
    std::string failure;
    struct NodeView {
        uint32_t flags, a, b;
        std::string name;
    };
    const auto view = [&](uint64_t index, bool& ok) -> NodeView {
        ok = false;
        if (index >= count || starts[static_cast<size_t>(index)] == UINT64_MAX) return {};
        const uint64_t q = starts[static_cast<size_t>(index)];
        NodeView node{FsmRead32(table.data() + q, header.bigEndian), FsmRead32(table.data() + q + 4, header.bigEndian),
                      FsmRead32(table.data() + q + 8, header.bigEndian), {}};
        uint64_t s = q + 12 + ((node.flags & kDirectoryFlag) ? 0 : 4 * uint64_t{header.keyWords});
        uint64_t e = s;
        while (e < table.size() && table[e] != 0) ++e;
        if (e >= table.size()) return {};
        node.name = GameLower(std::string_view(reinterpret_cast<const char*>(table.data() + s), static_cast<size_t>(e - s)));
        ok = true;
        return node;
    };
    // 802520C0(table, archive, header, pathBuffer, index, &fileNo, &keyWords): recursion through the next sibling;
    // only files advance the count; a directory node sets the count to its children and goes on at the next index.
    const std::function<bool(uint64_t, int)> walk = [&](uint64_t index, int depth) -> bool {
        result.maxDepth = std::max(result.maxDepth, depth);
        if (depth > 100000) {
            failure = "walk deeper than 100000 levels";
            return false;
        }
        uint64_t i = 0;
        uint64_t limit = 1;
        while (i < limit) {
            bool ok = false;
            const NodeView node = view(index, ok);
            if (!ok) {
                failure = "node " + std::to_string(index) + " cannot be read";
                return false;
            }
            if ((node.flags & kDirectoryFlag) == 0) {
                const std::string path = prefix + node.name;
                uint32_t sum = 0;
                for (const char c : path) sum += static_cast<unsigned char>(c);
                result.list.push_back({path, node.a, node.b, sum});
                ++i;
            } else {
                if (node.a != 0) {
                    if (node.a <= index) {
                        failure = "directory node " + std::to_string(index) + " points back to " + std::to_string(node.a);
                        return false;
                    }
                    const std::string saved = prefix;
                    if (!walk(node.a, depth + 1)) return false;
                    prefix = saved;
                }
                if (!node.name.empty()) prefix += node.name + "/";
                limit = node.b;
                i = 0;
            }
            ++index;
        }
        return true;
    };
    if (!walk(0, 0)) {
        result.error = failure;
        return result;
    }
    result.ok = true;
    return result;
}

const ListEntry* GameFind(const std::vector<ListEntry>& list, std::string_view path) {
    const std::string lower = GameLower(path);
    uint32_t sum = 0;
    for (const char c : lower) sum += static_cast<unsigned char>(c);
    for (const ListEntry& entry : list) {
        if (entry.sum == sum && entry.path == lower) return &entry;
    }
    return nullptr;
}

}  // namespace mods::fsm
