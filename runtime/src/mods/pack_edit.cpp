// Pack entry edits (runtime/include/mods/pack_edit.h; docs/mod-system-phase2.md step 3), pack.toml parsed with toml11.
#include "mods/pack_edit.h"

#include "mods/cache_file.h"
#include "mods/gx_texture.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>
#include <set>
#include <sstream>

#include <toml.hpp>

namespace mods {
namespace {

namespace fs = std::filesystem;
using TomlValue = toml::ordered_value;

std::string PackHex(uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llX", static_cast<unsigned long long>(value));
    return text;
}

fs::path PackPath(const std::string& utf8) { return fs::path(std::u8string(utf8.begin(), utf8.end())); }

std::string PackLower(std::string text) { return fsm::GameLower(text); }

std::string PackUpper(std::string text) {
    for (char& c : text) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 0x20);
    }
    return text;
}

bool PackPrintableAscii(std::string_view text) {
    for (const char c : text) {
        const auto u = static_cast<unsigned char>(c);
        if (u < 0x20 || u > 0x7E) return false;
    }
    return true;
}

int PackLine(const TomlValue& value) {
    const auto& location = value.location();
    if (!location.is_ok()) return 0;
    return static_cast<int>(location.first_line_number());
}

std::string PackKeysText(const std::vector<uint32_t>& keys) {
    std::string text = "keys [";
    for (size_t i = 1; i < keys.size(); ++i) text += (i > 1 ? ", " : "") + PackHex(keys[i]);
    return text + "]";
}

}  // namespace

namespace pack {

std::vector<size_t> Pack::Files() const {
    std::vector<size_t> files;
    for (size_t i = 0; i < items.size(); ++i) {
        if (!items[i].directory) files.push_back(i);
    }
    return files;
}

std::optional<Pack> ReadPack(const uint8_t* data, size_t size, std::string* error) {
    const auto fail = [&](std::string text) -> std::optional<Pack> {
        if (error) *error = std::move(text);
        return std::nullopt;
    };
    std::string why;
    const std::optional<fsm::Header> header = fsm::ParseHeader(data, size, &why);
    if (!header) return fail("its header: " + why);
    if (header->TableStart() + header->tableSize > size) return fail("its node table runs past the pack");
    std::vector<uint8_t> table;
    if (!fsm::UnpackChunk(data + header->TableStart(), header->tableSize, table, &why)) {
        return fail("its node table: " + why);
    }
    Pack pack;
    pack.header = *header;
    if (uint64_t{header->files} + header->directories == 0) return pack;
    const auto nodes = fsm::ParseNodes(table, *header, &why);
    if (!nodes) return fail("its node table: " + why);
    const uint64_t dataStart = header->DataStart();
    uint64_t serial = 1;
    for (const fsm::Node& node : *nodes) {
        Item item;
        item.directory = node.directory;
        item.node = node;
        item.serial = serial++;
        if (!node.directory) {
            const uint64_t at = dataStart + uint64_t{node.a} * header->align;
            if (at + node.b > size) {
                return fail("entry " + node.name + " (block " + PackHex(node.a) + ", " + PackHex(node.b) +
                            " bytes) runs past the pack");
            }
            item.chunk.assign(data + at, data + at + node.b);
        }
        pack.items.push_back(std::move(item));
    }
    return pack;
}

std::optional<std::vector<uint8_t>> WritePack(const Pack& pack, std::string* error) {
    const uint64_t align = pack.header.align;
    std::vector<fsm::Node> nodes;
    nodes.reserve(pack.items.size());
    uint64_t block = 0;
    for (const Item& item : pack.items) {
        fsm::Node node = item.node;
        node.directory = item.directory;
        if (!item.directory) {
            if (block > 0xFFFFFFFFull || item.chunk.size() > 0xFFFFFFFFull) {
                if (error) *error = "the pack passes 32-bit blocks or sizes";
                return std::nullopt;
            }
            node.a = static_cast<uint32_t>(block);
            node.b = static_cast<uint32_t>(item.chunk.size());
            node.keys.resize(pack.header.keyWords, 0);
            block += (item.chunk.size() + align - 1) / align;
        }
        nodes.push_back(std::move(node));
    }
    const auto written = fsm::WriteNodeList(nodes, pack.header.keyWords, pack.header.bigEndian, pack.header.indexWidth,
                                            error);
    if (!written) return std::nullopt;
    std::vector<uint8_t> out = fsm::WriteHead(*written, pack.header);
    const uint64_t dataStart = out.size();
    for (size_t i = 0; i < pack.items.size(); ++i) {
        const Item& item = pack.items[i];
        if (item.directory) continue;
        out.resize(static_cast<size_t>(dataStart + uint64_t{nodes[i].a} * align), 0);
        out.insert(out.end(), item.chunk.begin(), item.chunk.end());
    }
    if (written->files == 0) out.resize(static_cast<size_t>(dataStart));
    return out;
}

bool UnpackItem(const Item& item, std::vector<uint8_t>& out, std::string* error) {
    return fsm::UnpackChunk(item.chunk.data(), item.chunk.size(), out, error);
}

uint8_t ItemMethod(const Item& item) { return item.chunk.size() >= fsm::kChunkHeaderSize ? item.chunk[1] : 0xFF; }

}  // namespace pack

const char* PackOpName(PackOp op) {
    switch (op) {
    case PackOp::Add: return "add";
    case PackOp::Replace: return "replace";
    case PackOp::Remove: return "remove";
    case PackOp::Patch: return "patch";
    case PackOp::Pictures: return "pictures";
    }
    return "?";
}

// ---- pack.toml ----

namespace {

class PackTomlParser {
public:
    PackTomlParser(const std::string& shown, std::vector<std::string>& errors) : shown_(shown), errors_(errors) {}

    void Error(int line, const std::string& text) {
        errors_.push_back(shown_ + (line > 0 ? ":" + std::to_string(line) : std::string()) + ": " + text);
    }

    bool Unsigned(const TomlValue& value, const std::string& key, uint64_t max, uint64_t& out) {
        if (!value.is_integer() || value.as_integer() < 0 || static_cast<uint64_t>(value.as_integer()) > max) {
            Error(PackLine(value), key + " must be an integer from 0 to " + PackHex(max));
            return false;
        }
        out = static_cast<uint64_t>(value.as_integer());
        return true;
    }

    bool Bytes(const TomlValue& value, std::vector<uint8_t>& out) {
        out.clear();
        if (value.is_string()) {
            std::string digits;
            for (const char c : value.as_string()) {
                if (c == ' ' || c == '_' || c == '\t') continue;
                if (!std::isxdigit(static_cast<unsigned char>(c))) {
                    Error(PackLine(value), "bytes: '" + std::string(1, c) + "' is not a hex digit");
                    return false;
                }
                digits += c;
            }
            if (digits.empty() || digits.size() % 2 != 0) {
                Error(PackLine(value), "bytes must hold an even, non-zero number of hex digits");
                return false;
            }
            for (size_t i = 0; i < digits.size(); i += 2) {
                out.push_back(static_cast<uint8_t>(std::stoul(digits.substr(i, 2), nullptr, 16)));
            }
            return true;
        }
        if (value.is_array() && !value.as_array().empty()) {
            for (const TomlValue& item : value.as_array()) {
                uint64_t b = 0;
                if (!Unsigned(item, "bytes", 0xFF, b)) return false;
                out.push_back(static_cast<uint8_t>(b));
            }
            return true;
        }
        Error(PackLine(value), "bytes must be a string of hex digits or an array of byte values");
        return false;
    }

    bool PatchItem(const TomlValue& value, PackPatchItem& item) {
        item.line = PackLine(value);
        if (!value.is_table()) {
            Error(item.line, "patch items must be tables such as { offset = 0x120, u16 = 1200 }");
            return false;
        }
        bool haveOffset = false;
        int values = 0;
        uint64_t repeat = 1;
        std::vector<uint8_t> bytes;
        bool ok = true;
        for (const auto& [key, field] : value.as_table()) {
            uint64_t n = 0;
            if (key == "offset") {
                haveOffset = Unsigned(field, "offset", 0x7FFFFFFFull, item.offset);
                ok = ok && haveOffset;
            } else if (key == "u8" || key == "u16" || key == "u32") {
                ++values;
                const int width = key == "u8" ? 1 : key == "u16" ? 2 : 4;
                if (!Unsigned(field, key, width == 4 ? 0xFFFFFFFFull : (1ull << (8 * width)) - 1, n)) {
                    ok = false;
                    continue;
                }
                bytes.clear();
                for (int i = width - 1; i >= 0; --i) bytes.push_back(static_cast<uint8_t>(n >> (8 * i)));
            } else if (key == "bytes") {
                ++values;
                ok = Bytes(field, bytes) && ok;
            } else if (key == "repeat") {
                ok = Unsigned(field, "repeat", 0x1000000, repeat) && ok;
                if (repeat == 0) {
                    Error(PackLine(field), "repeat must be 1 or more");
                    ok = false;
                }
            } else {
                Error(PackLine(field), "unknown patch key '" + key + "'");
                ok = false;
            }
        }
        if (!haveOffset && ok) {
            Error(item.line, "a patch item needs an offset");
            ok = false;
        }
        if (values != 1 && ok) {
            Error(item.line, "a patch item needs exactly one of u8, u16, u32, bytes");
            ok = false;
        }
        if (!ok) return false;
        item.bytes.reserve(bytes.size() * repeat);
        for (uint64_t i = 0; i < repeat; ++i) item.bytes.insert(item.bytes.end(), bytes.begin(), bytes.end());
        return true;
    }

    // { image = 0, file = "a.png", format = "c8", palette = "rgb5a3", fit = true | [w, h] }
    bool Picture(const TomlValue& value, PackPicture& picture) {
        picture.line = PackLine(value);
        if (!value.is_table()) {
            Error(picture.line, "pictures items must be tables such as { image = 0, file = \"select.png\" }");
            return false;
        }
        bool ok = true, haveImage = false;
        for (const auto& [key, field] : value.as_table()) {
            uint64_t n = 0;
            if (key == "image") {
                haveImage = Unsigned(field, "image", 0xFFFF, n);
                picture.image = static_cast<uint32_t>(n);
                ok = ok && haveImage;
            } else if (key == "file") {
                const std::string file = field.is_string() ? field.as_string() : std::string();
                std::string lower = file;
                for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (file.empty() || lower.size() < 4 || lower.compare(lower.size() - 4, 4, ".png") != 0) {
                    Error(PackLine(field), "file must name a .png next to pack.toml (or below it)");
                    ok = false;
                } else {
                    picture.file = file;
                }
            } else if (key == "format") {
                const auto format = field.is_string() ? gx::FormatByName(field.as_string()) : std::nullopt;
                if (!format) {
                    Error(PackLine(field), "format must be one of i4 i8 ia4 ia8 rgb565 rgb5a3 rgba8 c4 c8 c14x2 cmpr");
                    ok = false;
                } else {
                    picture.format = *format;
                }
            } else if (key == "palette") {
                const auto format = field.is_string() ? gx::PaletteFormatByName(field.as_string()) : std::nullopt;
                if (!format) {
                    Error(PackLine(field), "palette must be one of rgb5a3 rgb565 ia8");
                    ok = false;
                } else {
                    picture.palette = *format;
                }
            } else if (key == "fit") {
                if (field.is_boolean()) {
                    picture.fit = field.as_boolean();
                } else if (field.is_array() && field.as_array().size() == 2) {
                    uint64_t w = 0, h = 0;
                    if (Unsigned(field.as_array()[0], "fit", 1024, w) && Unsigned(field.as_array()[1], "fit", 1024, h) &&
                        w > 0 && h > 0) {
                        picture.fitSize = std::make_pair(static_cast<uint32_t>(w), static_cast<uint32_t>(h));
                    } else {
                        if (w == 0 || h == 0) Error(PackLine(field), "fit = [w, h] takes 1 to 1024 each");
                        ok = false;
                    }
                } else {
                    Error(PackLine(field), "fit must be true / false or [width, height]");
                    ok = false;
                }
            } else {
                Error(PackLine(field), "unknown pictures key '" + key + "'");
                ok = false;
            }
        }
        if (ok && !haveImage) {
            Error(picture.line, "a picture needs an image (its index in the TPL)");
            ok = false;
        }
        if (ok && picture.file.empty()) {
            Error(picture.line, "a picture needs a file (a .png)");
            ok = false;
        }
        return ok;
    }

    std::optional<PackEditRow> Row(const TomlValue& value) {
        PackEditRow row;
        row.line = PackLine(value);
        if (!value.is_table()) {
            Error(row.line, "[[entry]] must be a table");
            return std::nullopt;
        }
        bool ok = true, haveOp = false, haveName = false;
        for (const auto& [key, field] : value.as_table()) {
            uint64_t n = 0;
            if (key == "name") {
                if (!field.is_string() || field.as_string().empty()) {
                    Error(PackLine(field), "name must be a non-empty string");
                    ok = false;
                } else {
                    row.name = field.as_string();
                    haveName = true;
                }
            } else if (key == "index") {
                if (Unsigned(field, "index", 0xFFFFFF, n)) {
                    row.index = static_cast<int64_t>(n);
                } else {
                    ok = false;
                }
            } else if (key == "op") {
                haveOp = true;
                const std::string op = field.is_string() ? field.as_string() : std::string();
                if (op == "add") {
                    row.op = PackOp::Add;
                } else if (op == "replace") {
                    row.op = PackOp::Replace;
                } else if (op == "remove") {
                    row.op = PackOp::Remove;
                } else if (op == "patch") {
                    row.op = PackOp::Patch;
                } else if (op == "pictures") {
                    row.op = PackOp::Pictures;
                } else {
                    Error(PackLine(field), "op must be \"add\", \"replace\", \"remove\", \"patch\" or \"pictures\"");
                    ok = false;
                }
            } else if (key == "type") {
                if (Unsigned(field, "type", 0xFFFFFFFFull, n)) {
                    row.type = static_cast<uint32_t>(n);
                } else {
                    ok = false;
                }
            } else if (key == "keys") {
                if (!field.is_array() || field.as_array().size() != 4) {
                    Error(PackLine(field), "keys must be an array of 4 integers (key words 1-4)");
                    ok = false;
                    continue;
                }
                std::vector<uint32_t> keys;
                for (const TomlValue& k : field.as_array()) {
                    if (!Unsigned(k, "keys", 0xFFFFFFFFull, n)) {
                        ok = false;
                        break;
                    }
                    keys.push_back(static_cast<uint32_t>(n));
                }
                if (keys.size() == 4) row.keys = keys;
            } else if (key == "file") {
                if (!field.is_string() || field.as_string().empty()) {
                    Error(PackLine(field), "file must be a non-empty string");
                    ok = false;
                } else {
                    row.file = field.as_string();
                }
            } else if (key == "pictures") {
                if (!field.is_array() || field.as_array().empty()) {
                    Error(PackLine(field), "pictures must be a non-empty array of { image, file, format, palette, fit }");
                    ok = false;
                    continue;
                }
                for (const TomlValue& item : field.as_array()) {
                    PackPicture picture;
                    if (Picture(item, picture)) {
                        row.pictures.push_back(std::move(picture));
                    } else {
                        ok = false;
                    }
                }
            } else if (key == "patch") {
                if (!field.is_array() || field.as_array().empty()) {
                    Error(PackLine(field), "patch must be a non-empty array of { offset, u8 | u16 | u32 | bytes }");
                    ok = false;
                    continue;
                }
                for (const TomlValue& item : field.as_array()) {
                    PackPatchItem patch;
                    if (PatchItem(item, patch)) {
                        row.patch.push_back(std::move(patch));
                    } else {
                        ok = false;
                    }
                }
            } else {
                Error(PackLine(field), "unknown key '" + key + "' in [[entry]]");
                ok = false;
            }
        }
        if (!ok) return std::nullopt;
        if (!haveOp) {
            Error(row.line, "[[entry]] needs op = \"add\" | \"replace\" | \"remove\" | \"patch\" | \"pictures\"");
            return std::nullopt;
        }
        if (haveName == (row.index >= 0)) {
            Error(row.line, "[[entry]] needs a name or an index (one of them)");
            return std::nullopt;
        }
        if (row.op == PackOp::Add && !haveName) {
            Error(row.line, "op = \"add\" needs a name");
            return std::nullopt;
        }
        if ((row.op == PackOp::Add || row.op == PackOp::Replace) && row.file.empty()) {
            Error(row.line, std::string("op = \"") + PackOpName(row.op) + "\" needs a file");
            return std::nullopt;
        }
        if (row.op == PackOp::Add && !row.type && !row.keys) {
            Error(row.line, "op = \"add\" needs a type or keys (key word 1 picks the unpack handler)");
            return std::nullopt;
        }
        if (row.type && row.keys && (*row.keys)[0] != *row.type) {
            Error(row.line, "type " + PackHex(*row.type) + " differs from key word 1 " + PackHex((*row.keys)[0]));
            return std::nullopt;
        }
        if (row.op == PackOp::Patch && row.patch.empty()) {
            Error(row.line, "op = \"patch\" needs patch = [ ... ]");
            return std::nullopt;
        }
        if (row.op != PackOp::Patch && !row.patch.empty()) {
            Error(row.line, "patch belongs to op = \"patch\"");
            return std::nullopt;
        }
        if ((row.op == PackOp::Remove || row.op == PackOp::Patch || row.op == PackOp::Pictures) &&
            (!row.file.empty() || row.type || row.keys)) {
            Error(row.line, std::string("op = \"") + PackOpName(row.op) + "\" takes no file, type or keys");
            return std::nullopt;
        }
        if (row.op == PackOp::Pictures && row.pictures.empty()) {
            Error(row.line, "op = \"pictures\" needs pictures = [ { image, file }, ... ]");
            return std::nullopt;
        }
        if (row.op != PackOp::Pictures && !row.pictures.empty()) {
            Error(row.line, "pictures belongs to op = \"pictures\"");
            return std::nullopt;
        }
        return row;
    }

    std::vector<PackEditRow> Parse(std::string_view text) {
        std::vector<PackEditRow> rows;
        std::istringstream stream{std::string(text)};
        auto parsed = toml::try_parse<toml::ordered_type_config>(stream, shown_);
        if (parsed.is_err()) {
            for (const toml::error_info& error : parsed.unwrap_err()) {
                int line = 0;
                if (!error.locations().empty() && error.locations().front().first.is_ok()) {
                    line = static_cast<int>(error.locations().front().first.first_line_number());
                }
                std::string message = error.title();
                if (message.rfind("[error] ", 0) == 0) message.erase(0, 8);
                Error(line, "not valid TOML: " + message);
            }
            return rows;
        }
        const TomlValue& root = parsed.unwrap();
        for (const auto& [key, value] : root.as_table()) {
            if (key != "entry") {
                Error(PackLine(value), "unknown key '" + key + "' (pack.toml holds [[entry]] rows)");
                continue;
            }
            if (!value.is_array()) {
                Error(PackLine(value), "entry must be [[entry]] rows");
                continue;
            }
            for (const TomlValue& item : value.as_array()) {
                if (auto row = Row(item)) rows.push_back(std::move(*row));
            }
        }
        return rows;
    }

private:
    const std::string& shown_;
    std::vector<std::string>& errors_;
};

void PackCollect(const fs::path& directory, const std::string& relative, int depth, const std::string& id,
                 std::vector<PackEditFile>& out, std::vector<ReportLine>& report) {
    if (depth > 32) return;
    std::vector<fs::directory_entry> entries;
    std::error_code ec;
    for (fs::directory_iterator it(directory, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        entries.push_back(*it);
    }
    std::sort(entries.begin(), entries.end(), [](const fs::directory_entry& a, const fs::directory_entry& b) {
        return a.path().filename().u8string() < b.path().filename().u8string();
    });
    for (const fs::directory_entry& entry : entries) {
        std::error_code entryEc;
        const std::string name = cache::Utf8(entry.path().filename());
        if (entry.is_directory(entryEc)) {
            PackCollect(entry.path(), relative.empty() ? name : relative + "/" + name, depth + 1, id, out, report);
        } else if (name == kPackTomlFile) {
            const std::string shown = std::string("packs/oga2.apf/") + (relative.empty() ? "" : relative + "/") + name;
            if (relative.empty()) {
                report.push_back({ReportLine::Level::Warning, id,
                                  shown + ": a pack.toml belongs in the folder of its pack, "
                                          "packs/oga2.apf/<pack path>/pack.toml (skipped)"});
                continue;
            }
            const auto bytes = cache::ReadWhole(entry.path());
            if (!bytes) {
                report.push_back({ReportLine::Level::Error, id, shown + ": cannot be read (skipped)"});
                continue;
            }
            std::vector<std::string> errors;
            PackEditFile file;
            file.pack = relative;
            file.toml = entry.path();
            file.shown = shown;
            file.rows = ParsePackToml(std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size()),
                                      shown, errors);
            for (const std::string& error : errors) {
                report.push_back({ReportLine::Level::Error, id, error + " (row skipped)"});
            }
            out.push_back(std::move(file));
        }
    }
}

}  // namespace

std::vector<PackEditRow> ParsePackToml(std::string_view text, const std::string& shown,
                                       std::vector<std::string>& errors) {
    PackTomlParser parser(shown, errors);
    return parser.Parse(text);
}

std::vector<PackEditFile> CollectPackEdits(const fs::path& packsDirectory, const std::string& id,
                                           std::vector<ReportLine>& report) {
    std::vector<PackEditFile> files;
    std::error_code ec;
    if (fs::is_directory(packsDirectory, ec)) PackCollect(packsDirectory, "", 0, id, files, report);
    return files;
}

// ---- the rebuilt pack ----

PackBuildResult BuildPack(const PackBuildInput& input) {
    PackBuildResult result;
    const std::string firstId = input.layers.empty() ? std::string() : input.layers.front().id;
    std::string error;
    std::optional<pack::Pack> parsed = pack::ReadPack(input.base.data(), input.base.size(), &error);
    if (!parsed) {
        result.report.push_back({ReportLine::Level::Error, firstId,
                                 input.archive + ":" + input.pack + " cannot be read as a pack (" + error +
                                     "); its pack edits are not applied"});
        return result;
    }
    pack::Pack& pk = *parsed;
    const bool firstBigEndianChunk = [&] {
        for (const pack::Item& item : pk.items) {
            if (!item.directory && !item.chunk.empty()) return item.chunk[0] != 0;
        }
        return pk.header.bigEndian;
    }();
    uint64_t nextSerial = pk.items.size() + 1;

    struct Range {
        uint64_t begin = 0, end = 0;  // [begin, end)
        std::string mod;
    };
    std::map<uint64_t, std::vector<Range>> patched;  // serial -> ranges, as the patches left them
    bool applied = false;
    std::set<std::string> editors;

    const auto itemOf = [&](uint64_t serial) -> pack::Item* {
        for (pack::Item& item : pk.items) {
            if (!item.directory && item.serial == serial) return &item;
        }
        return nullptr;
    };
    const auto indexOf = [&](uint64_t serial) -> int64_t {
        int64_t index = 0;
        for (const pack::Item& item : pk.items) {
            if (item.directory) continue;
            if (item.serial == serial) return index;
            ++index;
        }
        return -1;
    };
    const auto keyZero = [](uint32_t old) -> uint32_t { return old > 0xFFFFFFu ? 0x6E000000u : 0x6Eu; };
    const std::string over = input.baseOwner == "vanilla" ? std::string()
                                                          : "; over the whole pack of mod '" + input.baseOwner + "'";

    for (const PackLayer& layer : input.layers) {
        const std::string& id = layer.id;
        const fs::path folder = layer.file.toml.parent_path();
        // The entries as the earlier mods left the pack: this mod's names and indexes name these.
        std::vector<uint64_t> snapshot;
        std::map<std::string, std::vector<uint64_t>> byName;
        for (const pack::Item& item : pk.items) {
            if (item.directory) continue;
            snapshot.push_back(item.serial);
            byName[PackLower(item.node.name)].push_back(item.serial);
        }
        for (const PackEditRow& row : layer.file.rows) {
            const std::string where = layer.file.shown + ":" + std::to_string(row.line) + ": ";
            const auto rowError = [&](const std::string& text) {
                result.report.push_back({ReportLine::Level::Error, id, where + text + " (row skipped)"});
            };
            const std::string lowerName = PackLower(row.name);
            const auto readFile = [&](std::vector<uint8_t>& out) -> bool {
                const fs::path path = folder / PackPath(row.file);
                const auto bytes = cache::ReadWhole(path);
                if (!bytes) {
                    rowError("file " + row.file + " cannot be read");
                    return false;
                }
                if (bytes->size() > 0x7FFFFFFFull - fsm::kChunkHeaderSize) {
                    rowError("file " + row.file + " is 2 GiB or larger");
                    return false;
                }
                out = *bytes;
                return true;
            };
            const auto keysFor = [&](std::vector<uint32_t> keys, uint32_t oldKeyZero) {
                keys.resize(std::max<size_t>(pk.header.keyWords, 1), 0);
                keys[0] = keyZero(oldKeyZero);
                if (row.keys) {
                    for (size_t k = 0; k < 4 && k + 1 < keys.size(); ++k) keys[k + 1] = (*row.keys)[k];
                }
                if (row.type && keys.size() > 1) keys[1] = *row.type;
                keys.resize(pk.header.keyWords);
                return keys;
            };

            if (row.op == PackOp::Add) {
                const bool exists = std::any_of(pk.items.begin(), pk.items.end(), [&](const pack::Item& other) {
                    return !other.directory && PackLower(other.node.name) == lowerName;
                });
                if (exists) {
                    rowError("the pack already has an entry " + lowerName + " (use op = \"replace\")");
                    continue;
                }
                if (row.name.size() > kPackMaxEntryName || !PackPrintableAscii(row.name) ||
                    row.name.find('/') != std::string::npos) {
                    rowError("an entry name has at most " + std::to_string(kPackMaxEntryName) +
                             " printable ASCII characters and no '/'");
                    continue;
                }
                if (pk.header.keyWords < 2) {
                    rowError("the pack's file nodes have no key words to hold a type");
                    continue;
                }
                std::vector<uint8_t> data;
                if (!readFile(data)) continue;
                pack::Item item;
                item.node.name = PackUpper(row.name);
                uint32_t styleKeyZero = 0x78;
                for (const pack::Item& other : pk.items) {
                    if (!other.directory && !other.node.keys.empty()) {
                        styleKeyZero = other.node.keys[0];
                        break;
                    }
                }
                item.node.keys = keysFor({}, styleKeyZero);
                item.chunk = fsm::StoredChunk(data, firstBigEndianChunk);
                item.serial = nextSerial++;
                size_t at = 0;  // after the last file node, before the developer's directories
                for (size_t i = 0; i < pk.items.size(); ++i) {
                    if (!pk.items[i].directory) at = i + 1;
                }
                const std::vector<uint32_t> keys = item.node.keys;
                pk.items.insert(pk.items.begin() + static_cast<std::ptrdiff_t>(at), std::move(item));
                applied = true;
                editors.insert(id);
                result.edits.push_back({input.archive, input.pack, lowerName, indexOf(nextSerial - 1), "add", id,
                                        PackHex(data.size()) + " bytes, " + PackKeysText(keys) + over});
                continue;
            }

            // The entry the row names, in the pack as the earlier mods left it.
            uint64_t serial = 0;
            if (row.index >= 0) {
                if (static_cast<uint64_t>(row.index) >= snapshot.size()) {
                    rowError("index " + std::to_string(row.index) + " is past the pack's " +
                             std::to_string(snapshot.size()) + " entries");
                    continue;
                }
                serial = snapshot[static_cast<size_t>(row.index)];
            } else {
                const auto found = byName.find(lowerName);
                if (found == byName.end()) {
                    rowError("the pack has no entry " + lowerName);
                    continue;
                }
                if (found->second.size() > 1) {
                    rowError(std::to_string(found->second.size()) + " entries are named " + lowerName +
                             " (use index)");
                    continue;
                }
                serial = found->second.front();
            }
            pack::Item* item = itemOf(serial);
            if (!item) {
                rowError("the entry was removed by an earlier row of this mod");
                continue;
            }
            const std::string entryName = PackLower(item->node.name);
            const int64_t entryIndex = indexOf(serial);
            const auto dropPatches = [&](const char* what) {
                const auto it = patched.find(serial);
                if (it == patched.end()) return;
                std::set<std::string> others;
                for (const Range& r : it->second) {
                    if (r.mod != id) others.insert(r.mod);
                }
                for (const std::string& other : others) {
                    result.report.push_back({ReportLine::Level::Warning, id,
                                             where + what + " " + entryName + " of " + input.pack +
                                                 ", which mod '" + other + "' patched; its patch is dropped"});
                }
                patched.erase(it);
            };

            if (row.op == PackOp::Remove) {
                dropPatches("removes");
                pk.items.erase(pk.items.begin() + (item - pk.items.data()));
                applied = true;
                editors.insert(id);
                result.edits.push_back({input.archive, input.pack, entryName, entryIndex, "remove", id,
                                        over.empty() ? std::string() : over.substr(2)});
                continue;
            }

            if (row.op == PackOp::Replace) {
                std::vector<uint8_t> data;
                if (!readFile(data)) continue;
                dropPatches("replaces");
                const bool chunkBigEndian = !item->chunk.empty() ? item->chunk[0] != 0 : firstBigEndianChunk;
                const uint8_t oldMethod = pack::ItemMethod(*item);
                item->node.keys = keysFor(item->node.keys, item->node.keys.empty() ? 0x78 : item->node.keys[0]);
                item->chunk = fsm::StoredChunk(data, chunkBigEndian);
                applied = true;
                editors.insert(id);
                result.edits.push_back({input.archive, input.pack, entryName, entryIndex, "replace", id,
                                        PackHex(data.size()) + " bytes stored (was method " +
                                            std::to_string(oldMethod) + "), " + PackKeysText(item->node.keys) + over});
                continue;
            }

            if (row.op == PackOp::Pictures) {
                std::vector<uint8_t> data;
                if (!pack::UnpackItem(*item, data, &error)) {
                    rowError(entryName + " cannot be unpacked: " + error);
                    continue;
                }
                std::vector<gx::PictureEdit> pictureEdits;
                bool bad = false;
                for (const PackPicture& picture : row.pictures) {
                    const fs::path path = folder / PackPath(picture.file);
                    const auto bytes = cache::ReadWhole(path);
                    if (!bytes) {
                        rowError("file " + picture.file + " cannot be read");
                        bad = true;
                        break;
                    }
                    std::string why;
                    auto decoded = gx::ReadPng(bytes->data(), bytes->size(), &why);
                    if (!decoded) {
                        rowError(picture.file + ": " + why);
                        bad = true;
                        break;
                    }
                    gx::PictureEdit edit;
                    edit.image = picture.image;
                    edit.picture = std::move(*decoded);
                    edit.format = picture.format;
                    edit.paletteFormat = picture.palette;
                    edit.fit = picture.fit;
                    edit.fitSize = picture.fitSize;
                    edit.label = picture.file;
                    pictureEdits.push_back(std::move(edit));
                }
                if (bad) continue;
                std::string why, detail;
                auto rebuilt = gx::ReplacePictures(data, pictureEdits, &why, &detail);
                if (!rebuilt) {
                    rowError(entryName + ": " + why);
                    continue;
                }
                dropPatches("re-encodes pictures of");
                const bool chunkBigEndian = !item->chunk.empty() ? item->chunk[0] != 0 : firstBigEndianChunk;
                const uint8_t oldMethod = pack::ItemMethod(*item);
                if (!item->node.keys.empty()) item->node.keys[0] = keyZero(item->node.keys[0]);
                item->chunk = fsm::StoredChunk(*rebuilt, chunkBigEndian);
                applied = true;
                editors.insert(id);
                result.edits.push_back({input.archive, input.pack, entryName, entryIndex, "pictures", id,
                                        detail + "; " + PackHex(rebuilt->size()) + " bytes stored (was method " +
                                            std::to_string(oldMethod) + ")" + over});
                continue;
            }

            // Patch: the ranges first (E3), then the bytes.
            std::vector<uint8_t> data;
            if (!pack::UnpackItem(*item, data, &error)) {
                rowError(entryName + " cannot be unpacked: " + error);
                continue;
            }
            std::vector<Range> ranges;
            bool bad = false;
            for (const PackPatchItem& patch : row.patch) {
                const Range range{patch.offset, patch.offset + patch.bytes.size(), id};
                if (range.end > data.size()) {
                    rowError("the patch at " + PackHex(range.begin) + " (" + PackHex(patch.bytes.size()) +
                             " bytes) runs past the " + PackHex(data.size()) + " bytes of " + entryName);
                    bad = true;
                    break;
                }
                for (const Range& other : ranges) {
                    if (range.begin < other.end && other.begin < range.end) {
                        rowError("the patches at " + PackHex(other.begin) + " and " + PackHex(range.begin) +
                                 " of the row overlap");
                        bad = true;
                        break;
                    }
                }
                if (bad) break;
                if (const auto earlier = patched.find(serial); earlier != patched.end()) {
                    for (const Range& other : earlier->second) {
                        if (range.begin < other.end && other.begin < range.end) {
                            rowError("the patch " + PackHex(range.begin) + "-" + PackHex(range.end - 1) + " of " +
                                     entryName + " in " + input.pack + " overlaps " + PackHex(other.begin) + "-" +
                                     PackHex(other.end - 1) + " patched by mod '" + other.mod + "' (mods '" +
                                     other.mod + "' and '" + id + "' conflict)");
                            bad = true;
                            break;
                        }
                    }
                }
                if (bad) break;
                ranges.push_back(range);
            }
            if (bad) continue;
            std::string detail;
            for (size_t i = 0; i < row.patch.size(); ++i) {
                std::copy(row.patch[i].bytes.begin(), row.patch[i].bytes.end(),
                          data.begin() + static_cast<std::ptrdiff_t>(row.patch[i].offset));
                if (i < 4) {
                    detail += (i ? ", " : "") + PackHex(ranges[i].begin) + "-" + PackHex(ranges[i].end - 1);
                } else if (i == 4) {
                    detail += ", ...";
                }
            }
            const bool chunkBigEndian = !item->chunk.empty() ? item->chunk[0] != 0 : firstBigEndianChunk;
            const uint8_t oldMethod = pack::ItemMethod(*item);
            if (!item->node.keys.empty()) item->node.keys[0] = keyZero(item->node.keys[0]);
            item->chunk = fsm::StoredChunk(data, chunkBigEndian);
            auto& list = patched[serial];
            list.insert(list.end(), ranges.begin(), ranges.end());
            applied = true;
            editors.insert(id);
            result.edits.push_back({input.archive, input.pack, entryName, entryIndex, "patch", id,
                                    detail + " of " + PackHex(data.size()) + " bytes, stored (was method " +
                                        std::to_string(oldMethod) + ")" + over});
        }
        if (editors.count(id) != 0) {
            result.lastLayer = static_cast<int64_t>(layer.layer);
            result.mods.push_back(id);
        }
    }
    if (!applied) return result;
    auto bytes = pack::WritePack(pk, &error);
    if (!bytes) {
        result.report.push_back({ReportLine::Level::Error, result.mods.empty() ? firstId : result.mods.back(),
                                 input.archive + ":" + input.pack + " cannot be rebuilt: " + error +
                                     "; its pack edits are not applied"});
        result.edits.clear();
        result.mods.clear();
        result.lastLayer = -1;
        return result;
    }
    // Read back: the pack must parse, and its entries come back as written.
    const auto check = pack::ReadPack(bytes->data(), bytes->size(), &error);
    if (!check || check->Files().size() != pk.Files().size()) {
        result.report.push_back({ReportLine::Level::Error, result.mods.empty() ? firstId : result.mods.back(),
                                 input.archive + ":" + input.pack + ": the rebuilt pack does not read back (" + error +
                                     "); its pack edits are not applied"});
        result.edits.clear();
        result.mods.clear();
        result.lastLayer = -1;
        return result;
    }
    result.bytes = std::move(*bytes);
    return result;
}

}  // namespace mods
