#pragma once

// Pack entry edits (mod system phase 2 step 3, docs/mod-system-phase2.md E2 / E3, design 7.1; format: vault
// references/fsm "Node table", "Key words of a pack entry", "Chunk"). A pack (.pac inside oga2.apf) is an FSM_v1.2
// archive whose file nodes carry five key words and whose entries are chunks (0x20-byte header + method 0 / 3 / 7 data).
// On the disc every pack lists its files first and then the developer's directory nodes (PROJECT, OGA2, DATA_LNG ...),
// all with next index 0; the pack reader 802527C0 skips the directories and counts only files, so an entry's index is
// its place among the file nodes.
//
// A mod edits a pack with <mod>/packs/oga2.apf/<pack path>/pack.toml:
//
//   [[entry]]
//   name = "logo.gmf"            # or index = 19 (the entry's place among the files); matched without case
//   op = "patch"                 # add | replace | remove | patch
//   patch = [ { offset = 0x23020, bytes = "FFFF", repeat = 4096 } ]   # u8 / u16 / u32 (big-endian) or bytes
//
//   [[entry]]
//   name = "my_extra.tpl"
//   op = "add"                   # appended after the last file
//   type = 7                     # key word 1 (the unpack handler, references/menu-asset-formats)
//   keys = [7, 0x30, 0, 12]      # key words 1-4; key word 0, the method letter, is written by the writer
//   file = "my_extra.tpl"        # next to pack.toml
//
//   [[entry]]
//   name = "char_sel_nam.tpl"    # a GX TPL entry
//   op = "pictures"              # images re-encoded from PNGs (P244, mods/gx_texture.h)
//   pictures = [ { image = 0, file = "select0.png" },                          # the image's own format and palette
//                { image = 1, file = "name.png", format = "c4", fit = true } ] # fit: to the image's size ([w, h]: that)
//
// `bytes` is a string of hex digits (spaces allowed) or an array of byte values; `repeat` (default 1) repeats the value
// of any item. Offsets are in the unpacked entry.
//
// The rebuilt pack (BuildPack) keeps the base pack's header fields (byte order, align, byte 1, index width, key words)
// and its directory nodes, writes a stored (method 0) node table, and lays the entries out one after the other on the
// pack's align in table order. Unchanged entries keep their packed bytes (their chunk, method and chunk byte order);
// replaced, patched and added entries are stored chunks (method 0, decoder 80251F54), with key word 0 = 'n' (0x6E, in the
// byte position the entry's old key word 0 used). A patch decodes the entry (methods 0, 3 and 7) first. A pictures row
// decodes it too, reads each PNG (gx::ReadPng), re-encodes those images (gx::ReplacePictures: the image's format and
// palette format unless the row names others, its wrap / filter kept) and writes the TPL again in the game's layout; the
// entry's keys stay. `format` is i4 i8 ia4 ia8 rgb565 rgb5a3 rgba8 c4 c8 c14x2 cmpr, `palette` rgb5a3 rgb565 ia8. Like a
// replace it drops earlier patches of the entry; another mod's pictures row on the same entry applies over this one's
// result (different images of one TPL both apply).
//
// Order and merging (E3): rows apply in load order, and each mod's rows in file order. A mod's names and indexes name the
// entries of the pack as the earlier mods left it (its own removes do not shift its indexes). Byte patches of two mods on
// one entry merge when their ranges do not overlap; an overlap refuses the later row with an error naming both mods (and
// the other rows stay). A replace or remove of an entry another mod patched drops those patches (warning). A row that
// cannot apply (no such entry, an ambiguous name, a missing file, a patch past the entry, an added name that exists) is an
// error and skipped. Entry names are at most 31 characters (the entry record's 32-byte name at +0x1C).

#include "mods/fsm_writer.h"
#include "mods/report.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mods {

inline constexpr const char* kModPacksFolder = "packs";
inline constexpr const char* kPackTomlFile = "pack.toml";
inline constexpr uint32_t kPackWriterVersion = 1;
inline constexpr size_t kPackMaxEntryName = 31;

namespace pack {

// A node of a pack in table order: a directory node as read, or a file node with its packed bytes.
struct Item {
    bool directory = false;
    fsm::Node node;              // directory: as read; file: flags, keys and name (block and size come from WritePack)
    std::vector<uint8_t> chunk;  // file: the node's size in bytes from its block: chunk header + packed data
    uint64_t serial = 0;         // identity while edits apply
};

struct Pack {
    fsm::Header header;
    std::vector<Item> items;

    std::vector<size_t> Files() const;  // the item indexes of the file nodes, in order (index i = entry i)
};

std::optional<Pack> ReadPack(const uint8_t* data, size_t size, std::string* error = nullptr);
std::optional<std::vector<uint8_t>> WritePack(const Pack& pack, std::string* error = nullptr);

// The unpacked bytes of a file item (fsm::UnpackChunk: methods 0, 3, 7).
bool UnpackItem(const Item& item, std::vector<uint8_t>& out, std::string* error = nullptr);
// The chunk's method byte (+0x01); 0xFF for a chunk shorter than its header.
uint8_t ItemMethod(const Item& item);

}  // namespace pack

enum class PackOp { Add, Replace, Remove, Patch, Pictures };
const char* PackOpName(PackOp op);

struct PackPatchItem {
    uint64_t offset = 0;
    std::vector<uint8_t> bytes;  // the value (big-endian), repeated
    int line = 0;
};

// One picture of a pictures row.
struct PackPicture {
    uint32_t image = 0;
    std::string file;                 // a PNG, relative to pack.toml's folder
    std::optional<uint32_t> format;   // GX format; default the image's own
    std::optional<uint32_t> palette;  // palette format; default the image's own (RGB5A3 for a new one)
    bool fit = false;                 // fitted to the image's size
    std::optional<std::pair<uint32_t, uint32_t>> fitSize;
    int line = 0;
};

struct PackEditRow {
    std::string name;     // empty: by index
    int64_t index = -1;   // -1: by name
    PackOp op = PackOp::Patch;
    std::optional<uint32_t> type;
    std::optional<std::vector<uint32_t>> keys;  // key words 1-4
    std::string file;                           // relative to pack.toml's folder
    std::vector<PackPatchItem> patch;
    std::vector<PackPicture> pictures;
    int line = 0;
};

// One pack.toml of a mod.
struct PackEditFile {
    std::string pack;               // the pack's path inside the archive as the mod's folders spell it, '/' separated
    std::filesystem::path toml;     // <mod>/packs/oga2.apf/<pack>/pack.toml
    std::string shown;              // "packs/oga2.apf/<pack>/pack.toml", for messages
    std::vector<PackEditRow> rows;
};

// pack.toml's rows; problems go to `errors` ("<shown>:<line>: <text>"). A row with a problem is left out.
std::vector<PackEditRow> ParsePackToml(std::string_view text, const std::string& shown, std::vector<std::string>& errors);

// Every pack.toml under `packsDirectory` (<mod>/packs/oga2.apf), sorted by pack path; parse problems as report errors
// of `id`.
std::vector<PackEditFile> CollectPackEdits(const std::filesystem::path& packsDirectory, const std::string& id,
                                           std::vector<ReportLine>& report);

struct PackLayer {
    size_t layer = 0;  // index into the composer's sources
    std::string id;
    PackEditFile file;
};

struct PackBuildInput {
    std::string archive = "oga2.apf";
    std::string pack;                  // "/buff/top_main.pac"
    std::vector<uint8_t> base;         // the pack as the earlier layers left it
    std::string baseOwner = "vanilla"; // "vanilla", or the id of the mod whose whole file `base` is
    std::vector<PackLayer> layers;     // load order
};

struct PackBuildResult {
    std::optional<std::vector<uint8_t>> bytes;  // the rebuilt pack; nothing when no row applied
    std::vector<PackEdit> edits;                // the applied operations, in order
    std::vector<ReportLine> report;
    int64_t lastLayer = -1;                     // the last layer with an applied row
    std::vector<std::string> mods;              // the ids with applied rows, load order
};

PackBuildResult BuildPack(const PackBuildInput& input);

}  // namespace mods
