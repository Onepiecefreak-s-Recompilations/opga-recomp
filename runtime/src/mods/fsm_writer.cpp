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


// ---- method 7: zlib (RFC 1950) around deflate (RFC 1951), inflate 802555E4 ----

class FsmInflater {
public:
    FsmInflater(const uint8_t* data, size_t size, std::vector<uint8_t>& out) : data_(data), size_(size), out_(out) {}

    bool Run(std::string& error) {
        for (;;) {
            const uint32_t last = Bits(1);
            const uint32_t type = Bits(2);
            if (failed_) return Fail(error, "the stream ends inside a block header");
            bool ok = false;
            if (type == 0) {
                ok = Stored(error);
            } else if (type == 1) {
                ok = FixedBlock(error);
            } else if (type == 2) {
                ok = DynamicBlock(error);
            } else {
                return Fail(error, "block type 3");
            }
            if (!ok) return false;
            if (last) break;
        }
        bitCount_ = 0;  // the adler-32 starts on a byte
        return true;
    }

    size_t Position() const { return pos_; }

private:
    struct Huffman {
        uint16_t counts[16] = {};
        uint16_t symbols[320] = {};
    };

    static bool Fail(std::string& error, const char* text) {
        error = std::string("method 7: ") + text;
        return false;
    }

    uint32_t Bits(int need) {
        while (bitCount_ < need) {
            if (pos_ >= size_) {
                failed_ = true;
                return 0;
            }
            bitBuffer_ |= uint32_t{data_[pos_++]} << bitCount_;
            bitCount_ += 8;
        }
        const uint32_t value = bitBuffer_ & ((1u << need) - 1u);
        bitBuffer_ >>= need;
        bitCount_ -= need;
        return value;
    }

    // Canonical codes from code lengths; false when the set is over-subscribed.
    static bool Build(Huffman& h, const uint8_t* lengths, int count) {
        std::memset(h.counts, 0, sizeof(h.counts));
        for (int i = 0; i < count; ++i) ++h.counts[lengths[i]];
        h.counts[0] = 0;
        int left = 1;
        for (int len = 1; len < 16; ++len) {
            left <<= 1;
            left -= h.counts[len];
            if (left < 0) return false;
        }
        uint16_t offsets[16] = {};
        for (int len = 1; len < 15; ++len) offsets[len + 1] = static_cast<uint16_t>(offsets[len] + h.counts[len]);
        for (int i = 0; i < count; ++i) {
            if (lengths[i] != 0) h.symbols[offsets[lengths[i]]++] = static_cast<uint16_t>(i);
        }
        return true;
    }

    int Decode(const Huffman& h) {
        int code = 0, first = 0, index = 0;
        for (int len = 1; len < 16; ++len) {
            code |= static_cast<int>(Bits(1));
            if (failed_) return -1;
            const int count = h.counts[len];
            if (code - count < first) return h.symbols[index + (code - first)];
            index += count;
            first += count;
            first <<= 1;
            code <<= 1;
        }
        return -1;
    }

    bool Stored(std::string& error) {
        bitBuffer_ = 0;
        bitCount_ = 0;
        if (pos_ + 4 > size_) return Fail(error, "a stored block ends inside its length");
        const uint32_t len = data_[pos_] | (uint32_t{data_[pos_ + 1]} << 8);
        const uint32_t nlen = data_[pos_ + 2] | (uint32_t{data_[pos_ + 3]} << 8);
        pos_ += 4;
        if (len != (~nlen & 0xFFFFu)) return Fail(error, "a stored block's length check fails");
        if (pos_ + len > size_) return Fail(error, "a stored block runs past the data");
        out_.insert(out_.end(), data_ + pos_, data_ + pos_ + len);
        pos_ += len;
        return true;
    }

    bool Codes(const Huffman& lengthCodes, const Huffman& distanceCodes, std::string& error) {
        static const uint16_t kLengthBase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                                 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
        static const uint8_t kLengthExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                                 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
        static const uint16_t kDistBase[30] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,
                                               33,  49,  65,  97,  129, 193,  257,  385,  513,  769,
                                               1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
        static const uint8_t kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6,
                                               6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
        for (;;) {
            int symbol = Decode(lengthCodes);
            if (symbol < 0) return Fail(error, "a bad literal / length code");
            if (symbol < 256) {
                out_.push_back(static_cast<uint8_t>(symbol));
                continue;
            }
            if (symbol == 256) return true;
            symbol -= 257;
            if (symbol >= 29) return Fail(error, "a length symbol past 285");
            const uint32_t length = kLengthBase[symbol] + Bits(kLengthExtra[symbol]);
            const int d = Decode(distanceCodes);
            if (d < 0 || d >= 30) return Fail(error, "a bad distance code");
            const uint32_t distance = kDistBase[d] + Bits(kDistExtra[d]);
            if (failed_) return Fail(error, "the stream ends inside a match");
            if (distance > out_.size()) return Fail(error, "a match reaches before the start");
            const size_t from = out_.size() - distance;
            for (uint32_t i = 0; i < length; ++i) out_.push_back(out_[from + i]);
        }
    }

    bool FixedBlock(std::string& error) {
        struct Fixed {
            Huffman lengthCodes, distanceCodes;
            Fixed() {
                uint8_t lengths[288];
                int i = 0;
                for (; i < 144; ++i) lengths[i] = 8;
                for (; i < 256; ++i) lengths[i] = 9;
                for (; i < 280; ++i) lengths[i] = 7;
                for (; i < 288; ++i) lengths[i] = 8;
                Build(lengthCodes, lengths, 288);
                for (i = 0; i < 30; ++i) lengths[i] = 5;
                Build(distanceCodes, lengths, 30);
            }
        };
        static const Fixed fixed;  // thread-safe initialisation
        return Codes(fixed.lengthCodes, fixed.distanceCodes, error);
    }

    bool DynamicBlock(std::string& error) {
        static const uint8_t kOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
        const int nlen = static_cast<int>(Bits(5)) + 257;
        const int ndist = static_cast<int>(Bits(5)) + 1;
        const int ncode = static_cast<int>(Bits(4)) + 4;
        if (failed_) return Fail(error, "the stream ends inside a dynamic block header");
        if (nlen > 286 || ndist > 30) return Fail(error, "too many length or distance codes");
        uint8_t lengths[320] = {};
        for (int i = 0; i < ncode; ++i) lengths[kOrder[i]] = static_cast<uint8_t>(Bits(3));
        Huffman lengthCodes, distanceCodes;
        if (!Build(lengthCodes, lengths, 19)) return Fail(error, "bad code length codes");
        int index = 0;
        while (index < nlen + ndist) {
            int symbol = Decode(lengthCodes);
            if (symbol < 0) return Fail(error, "a bad code length code");
            if (symbol < 16) {
                lengths[index++] = static_cast<uint8_t>(symbol);
                continue;
            }
            uint8_t value = 0;
            int repeat = 0;
            if (symbol == 16) {
                if (index == 0) return Fail(error, "a repeat with no earlier length");
                value = lengths[index - 1];
                repeat = 3 + static_cast<int>(Bits(2));
            } else if (symbol == 17) {
                repeat = 3 + static_cast<int>(Bits(3));
            } else {
                repeat = 11 + static_cast<int>(Bits(7));
            }
            if (index + repeat > nlen + ndist) return Fail(error, "code lengths past the counts");
            while (repeat-- > 0) lengths[index++] = value;
        }
        if (failed_) return Fail(error, "the stream ends inside the code lengths");
        if (lengths[256] == 0) return Fail(error, "no end-of-block code");
        if (!Build(lengthCodes, lengths, nlen) || !Build(distanceCodes, lengths + nlen, ndist)) {
            return Fail(error, "bad literal / length or distance codes");
        }
        return Codes(lengthCodes, distanceCodes, error);
    }

    const uint8_t* data_;
    size_t size_;
    std::vector<uint8_t>& out_;
    size_t pos_ = 0;
    uint32_t bitBuffer_ = 0;
    int bitCount_ = 0;
    bool failed_ = false;
};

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

bool DecodeMethod7(const uint8_t* packed, size_t size, size_t unpackedSize, std::vector<uint8_t>& out,
                   std::string* error) {
    if (size < 6) {
        FsmSetError(error, "method 7: shorter than a zlib stream");
        return false;
    }
    const uint32_t cmf = packed[0], flg = packed[1];
    if ((cmf & 0x0F) != 8 || (cmf >> 4) > 7 || ((cmf << 8) | flg) % 31 != 0 || (flg & 0x20) != 0) {
        FsmSetError(error, "method 7: no zlib header (" + FsmHex((cmf << 8) | flg) + ")");
        return false;
    }
    std::vector<uint8_t> o;
    o.reserve(unpackedSize);
    FsmInflater inflater(packed + 2, size - 2, o);
    std::string failure;
    if (!inflater.Run(failure)) {
        FsmSetError(error, failure);
        return false;
    }
    const size_t end = 2 + inflater.Position();
    if (end + 4 > size) {
        FsmSetError(error, "method 7: no adler-32 after the data");
        return false;
    }
    uint32_t a = 1, b = 0;
    for (const uint8_t byte : o) {
        a = (a + byte) % 65521u;
        b = (b + a) % 65521u;
    }
    const uint32_t stored = (uint32_t{packed[end]} << 24) | (uint32_t{packed[end + 1]} << 16) |
                            (uint32_t{packed[end + 2]} << 8) | packed[end + 3];
    if (((b << 16) | a) != stored) {
        FsmSetError(error, "method 7: the adler-32 does not match");
        return false;
    }
    if (o.size() != unpackedSize) {
        FsmSetError(error, "method 7: " + FsmHex(o.size()) + " bytes unpacked, the header says " + FsmHex(unpackedSize));
        return false;
    }
    out = std::move(o);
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
    case 7:
        return DecodeMethod7(data, std::min<size_t>(left, packed), unpacked, out, error);
    default:
        FsmSetError(error, "chunk method " + std::to_string(method) + " (0, 3 and 7 are read)");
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

std::optional<WrittenTable> WriteNodeList(const std::vector<Node>& nodes, uint32_t keyWords, bool bigEndian,
                                          uint32_t indexWidth, std::string* error) {
    WrittenTable table;
    const size_t width = indexWidth ? 4 : 2;
    std::vector<uint8_t> offsets;
    std::vector<uint8_t> body;
    uint64_t names = 0;
    for (const Node& node : nodes) {
        if (width == 2 && names > 0xFFFF) {
            FsmSetError(error, "the names pass the 0xFFFF of a u16 name offset");
            return std::nullopt;
        }
        if (width == 4) {
            FsmPut32(offsets, static_cast<uint32_t>(names), bigEndian);
        } else {
            FsmPut16(offsets, static_cast<uint16_t>(names), bigEndian);
        }
        if (node.directory) {
            FsmPut32(body, node.flags | kDirectoryFlag, bigEndian);
            FsmPut32(body, node.a, bigEndian);
            FsmPut32(body, node.b, bigEndian);
            ++table.directories;
        } else {
            FsmPut32(body, node.flags & ~kDirectoryFlag, bigEndian);
            FsmPut32(body, node.a, bigEndian);
            FsmPut32(body, node.b, bigEndian);
            for (uint32_t k = 0; k < keyWords; ++k) FsmPut32(body, k < node.keys.size() ? node.keys[k] : 0, bigEndian);
            ++table.files;
        }
        body.insert(body.end(), node.name.begin(), node.name.end());
        body.push_back(0);
        FsmPadTo(body, 4);
        names += FsmPaddedNameSize(node.name);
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
