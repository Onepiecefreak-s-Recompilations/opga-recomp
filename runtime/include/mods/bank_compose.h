#pragma once

// .nxd bank slots (mod system phase 2 step 4, docs/mod-system-phase2.md E2 / E3 / E5; format: vault references/fsm
// "Bank files (.nxd)", "Readers and slot indexes"). A bank is a file of oga2.apf made of complete FSM packs of one slot
// size glued together, each padded with zeros to the slot size; it has no header, and the game reads slot i at
// i * slot size with a slot size the caller knows (801552B4 / 80155440). No reader compares the index with the slot
// count, so slots appended to a bank are read once something produces their index.
//
// Mod paths:
//   files/oga2.apf/<bank>/<slot>.pac       replaces slot <slot> (decimal, up to nine digits, "0005.pac" = slot 5);
//                                          slot = the current count appends one slot
//   files/oga2.apf/<bank>/+<name>.pac      appends a slot at the next free index
//   packs/oga2.apf/<bank>/<slot>/pack.toml edits the pack of slot <slot> (mods/pack_edit.h), on top of the slot as the
//                                          files/ layers left it
//
// Order (E3): per mod in load order, first its <slot>.pac files by index (so 133.pac then 134.pac append in a row),
// then its +<name>.pac files by file name; then the pack edits, per slot in load order. A later mod's slot file wins
// and its report row names the mod it replaces. A slot index past the count (a gap) is a warning and skipped: a gap
// would be a slot of zeros, which no reader can take for a pack. Two files of one mod naming one slot: the first by file
// name is taken, the other is an error. A slot pack larger than the slot size, an empty file or a file that is not an
// FSM_v1.2 pack is a load error of that file (skipped).
//
// The bank as the files/ layers leave it before its slots are edited is the base: the archive's entry, whose size must
// be the table's slot size x slot count (another size refuses the slot edits of that bank with an error), or the whole
// .nxd of the last mod that replaced it, whose size must be a multiple of the slot size; slot files and pack edits of
// mods earlier than that mod are not applied (warning).
//
// ComposeBank returns the bank as parts: runs of untouched slots from the base, each mod slot file (its own length;
// the rest of the slot is a gap the range map reads as zeros), and each rebuilt slot pack from the set's cache
// (Cache/mods/<set-hash>/packs/<bank>/<slot>.pac with a stamp beside it) or from memory. ComposeApf
// (mods/archive_compose.h) places them as the bank's entry of the composed oga2.apf; each mod-owned part is labelled
// "/<bank>#<slot>", so the first read of a slot logs "[mods] oga2.apf:/treasure/gallery_n.nxd#5 from <id>".

#include "mods/pack_edit.h"
#include "mods/report.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mods {

inline constexpr uint32_t kBankWriterVersion = 1;

// The five banks of the disc's oga2.apf (vault references/fsm "Bank files (.nxd)"); paths lower case.
struct BankSpec {
    const char* path;   // "treasure/gallery_n.nxd"
    uint32_t slotSize;
    uint32_t slots;     // on the disc
};
inline constexpr BankSpec kBanks[] = {
    {"buff/adv_loot.nxd", 0xE800, 133},
    {"buff/eventface.nxd", 0x1800, 137},
    {"buff/nex_pac_list.nxd", 0xA000, 515},  // the slot size the game uses is read from btlevetbl.tbl (0xA000)
    {"card/card_normal.nxd", 0x15000, 266},
    {"treasure/gallery_n.nxd", 0x66800, 120},
};

// The bank at a lower-case archive path, or nullptr.
const BankSpec* FindBank(std::string_view path);

// A slot file name: "<digits>.pac" (index) or "+<name>.pac" (append); the extension without case. Nothing otherwise.
struct BankSlotName {
    bool append = false;
    uint32_t index = 0;
};
std::optional<BankSlotName> ParseBankSlotName(std::string_view name);
// A slot folder name of packs/oga2.apf/<bank>/: decimal digits only, up to nine.
std::optional<uint32_t> ParseBankSlotFolder(std::string_view name);

// A file of a mod's files/oga2.apf/<bank>/.
struct BankSlotFile {
    size_t layer = 0;
    std::string name;  // the file name as the mod spells it
    std::filesystem::path host;
    uint64_t size = 0;
};

// A pack.toml of a mod's packs/oga2.apf/<bank>/<slot>/.
struct BankSlotEdit {
    uint32_t slot = 0;
    PackLayer layer;
};

// One part of the composed bank, at `offset` in the bank.
struct BankPart {
    enum class From { Base, Mod, Cache, Memory };
    uint64_t offset = 0;
    uint64_t length = 0;
    From from = From::Base;
    uint64_t sourceOffset = 0;  // Base: the offset in the base bank; else 0
    std::filesystem::path host; // Mod, Cache
    std::shared_ptr<const std::vector<uint8_t>> blob;  // Memory
    int64_t layer = -1;         // the owning source (Mod, Cache, Memory); -1 for Base (the base's owner)
    std::string label;          // Mod, Cache, Memory: "/<bank>#<slot>"
};

struct BankComposeInput {
    std::string archive = "oga2.apf";
    const BankSpec* bank = nullptr;
    std::filesystem::path baseHost;   // the file the base bank is in
    uint64_t baseOffset = 0;          // where the bank starts in it
    uint64_t baseSize = 0;
    std::string baseOwner = "vanilla";  // "vanilla" (the archive's entry) or the id of the mod whose whole .nxd it is
    size_t minLayer = 0;              // slot files and edits of earlier layers are not applied
    std::vector<std::string> ids;     // the sources' ids, by layer
    std::vector<BankSlotFile> files;  // load order, each mod's files by name
    std::vector<BankSlotEdit> edits;  // load order
    std::filesystem::path cacheDirectory;  // Cache/mods/<set-hash>; empty: rebuilt slots stay in memory
    std::filesystem::path stampBase;       // the archive file, for the stamps
    uint64_t stampBaseSize = 0;
};

struct BankComposeResult {
    bool composed = false;          // false: no slot changed (or refused); `parts` is empty
    std::vector<BankPart> parts;    // by offset
    uint64_t size = 0;              // slots x slot size
    uint32_t slots = 0;
    uint32_t baseSlots = 0;
    uint32_t replaced = 0, appended = 0, rebuilt = 0;
    int64_t lastLayer = -1;         // the last layer with a slot change
    std::vector<ArchiveEntry> entries;  // one per applied slot file and rebuilt slot, in the order applied
    std::vector<PackEdit> packEdits;
    std::vector<ReportLine> report;
};

BankComposeResult ComposeBank(const BankComposeInput& input);

}  // namespace mods
