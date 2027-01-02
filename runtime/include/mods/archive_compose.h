#pragma once

// The composed oga2.apf (mod system phase 2 step 1, docs/mod-system-phase2.md E1-E5; vault references/fsm "Writing a
// node table", "Boot headroom"). ComposeApf takes the archive the DVD layer would serve (the disc's oga2.apf, or the
// whole-file replacement of a mod), and the files/oga2.apf/ folders of the mods that are on, in load order, and returns
// a range map (mods/composed_file.h):
//
//   [0, data)                         header + stored node table, from Cache/mods/<set-hash>/oga2.apf.head
//   [data, data + vanilla data)       the archive's data area as it is (so every vanilla block number stays valid)
//   [data + block * align, + size)    each replaced or added entry, from the mod's file, in blocks after the vanilla data
//
// Mod paths (E2): files/oga2.apf/<path inside the archive>, matched without case like the game's lookup 80252DD4. An
// existing path replaces that entry (its node's block and size are rewritten); a new path adds a file node, with its
// directories created as needed (new names are written upper case, as on the disc). Later mods win (E3): every mod
// file gets one ArchiveEntry row (over the disc's entry, an earlier mod's, or new), so a path two mods serve has two.
// Skipped with a warning: a file where the archive has a folder, a folder where it has a file (other than the folder of
// one of the five .nxd banks, below).
//
// Limits (E5) refuse the whole composition with an error, and the archive is served as it is: a path longer than 63
// characters or with a character outside printable ASCII, two files of one mod that name one entry, a file of 4 GiB or
// more, a composed archive of 2 GiB or more (the lookup returns offsets as an int), more than 3,762 files in all (the
// 1,362 of the disc plus 2,400: each file costs 0x4C bytes of heap 1 for the life of the game, and the replay of the
// boot fails at 2,481 added), and a walk deeper than 300 levels (each level is a 0x90-byte frame on the 64 KiB boot
// stack). Every composed table is read back with the ports of the walk 802520C0 and the lookup 80252DD4 before it is
// served.
//
// Pack edits (step 3, mods/pack_edit.h): each source may also name its packs/oga2.apf/ folder. Every pack.toml there edits
// the pack at its folder's path, on top of the pack as the files/ layers left it: the archive's own, or the whole-file
// replacement of the last mod that replaced it (a pack.toml of a mod earlier than that one is not applied, warning; one of
// that mod or a later one is, and its report rows say so). The rebuilt pack replaces the entry like a mod file; its
// bytes are written to <cacheDirectory>/packs/<pack path> with <pack path>.stamp beside it, as for the head, and its
// range is owned by the last mod whose rows applied (the first-read log line names that mod).
//
// Bank slots (step 4, mods/bank_compose.h): files/oga2.apf/<bank>/<slot>.pac and +<name>.pac, and
// packs/oga2.apf/<bank>/<slot>/pack.toml, edit the slots of the five .nxd banks. The bank is composed over the bank as the
// files/ layers left it (the archive's entry, or the whole .nxd of the last mod that replaced it) and placed like a
// replaced entry, but as a list of ranges: runs of untouched slots from the base, each mod's slot file (the rest of its
// slot reads as zeros) and each rebuilt slot from <cacheDirectory>/packs/<bank>/<slot>.pac. Slot files are not archive
// paths: the E5 path checks do not apply to them. Each slot range is labelled "/<bank>#<slot>".
//
// The cache (E4): the head is written once per set to <cacheDirectory>/oga2.apf.head with oga2.apf.stamp beside it (the
// writer version, the base archive's size and time, the head's size and FNV-1a 64). A start that finds both matching
// the head it built reuses the file; anything else (a missing part, another writer version, another disc, other mod
// files) writes them again. Without a cache folder, or when it cannot be written, the head is served from memory.

#include "mods/composed_file.h"
#include "mods/fsm_writer.h"
#include "mods/pack_edit.h"
#include "mods/report.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace mods {

inline constexpr const char* kApfName = "oga2.apf";
inline constexpr const char* kApfHeadFile = "oga2.apf.head";
inline constexpr const char* kApfStampFile = "oga2.apf.stamp";
inline constexpr uint32_t kApfWriterVersion = 1;

struct ApfLimits {
    size_t maxPathLength = 63;
    size_t maxFiles = 1362 + 2400;
    int maxWalkDepth = 300;
    uint64_t maxSize = 0x7FFFFFFFull;
};

// A file of an extended stage (phase 5 step 2, mods/stage_content.h H2 / H3), composed under its canonical name after the
// files/, packs/ and bank layers: a whole pack of the mod (`host`), or a derived pack: a copy of `from` (an archive
// path, as the earlier layers left it) or of `fromHost` (a mod file), with the entry edits of `edits` (pack.toml rows,
// mods/pack_edit.h) applied. A derived pack is written to <cacheDirectory>/packs/<path> with its stamp, like a rebuilt
// pack. A canonical path a mod's files/ layer also names is replaced (warning).
struct ApfStageFile {
    std::string path;                     // the canonical archive path: "stage/x40_0.pac"
    std::string stage;                    // "stage-reskin:docks"
    std::string key;                      // "files.main"
    std::filesystem::path host;           // a whole pack; empty: derived
    std::string from;                     // derived: the archive path of the source pack; empty: fromHost
    std::filesystem::path fromHost;       // derived from a mod file
    std::filesystem::path edits;          // derived: the edits file (pack.toml format); empty: a plain copy
    std::string shown;                    // "content/stages/docks/stage.toml files.main", for messages
    // Phase 9 step 9 (mods/support_content.h): not 0 for a support pack: key word 3 of every file node that holds a
    // vanilla support type (0x2000-0x203B) becomes this type, after the edits (a whole pack is rebuilt for it).
    uint32_t supportType = 0;
};

// What became of a stage file.
struct ApfStageResult {
    std::string path;                     // "stage/x40_0.pac"
    std::string stage;
    std::string key;
    std::string mod;
    bool ok = false;
    uint64_t size = 0;
    uint64_t fnv = 0;                     // FNV-1a 64 of the served bytes
    size_t operations = 0;                // entry operations of a derived pack
    std::string why;                      // !ok: the reason
    bool alias = false;                   // phase 6 step 2: an alias of another entry's data (ApfAliasRule)
    std::string aliasOf;                  // ... that entry: "chara/luf_2p_a.pac"
};

// Phase 6 step 2 (mods/chara_content.h I3): every archive path that matches `pattern` (an ECMAScript regex over the
// lower-case path, whole match) is also served as `replace` (with $1 ... from the match), after the stage and character
// files of all sources, as an alias: a new entry over the same data (the archive's bytes, or the mod file or rebuilt
// pack an earlier layer put there), no copy. A target another file already added is skipped (a role wins).
struct ApfAliasRule {
    std::string pattern;                  // R"(chara/luf((?:_w|s|_e)?_[0-9]+p_[a-d])\.pac)"
    std::string replace;                  // "chara/x20$1.pac"
    std::string owner;                    // "chara-files:red"
    std::string key;                      // "files" (for messages)
};

// Phase 9 step 6 (mods/item_types.h): a model (0x21) or motion (0x22) entry of an added item or hazard, added to every
// stage pack (stage/<name>_0.pac) that carries the vanilla item set (a 0x21 entry whose key 3 is the barrel 0x1000),
// after its last file entry, with keys [type, key, typeId, 0]. The packs are rebuilt after every layer above (so an
// extended stage's derived pack gets them too) and cached as <cacheDirectory>/packs/items/<pack path>.
struct ApfItemModel {
    std::string name;                     // the entry name: "x1302.gmf"
    uint32_t type = 0x21;                 // key word 1: 0x21 model, 0x22 motion
    uint32_t key = 0;                     // key word 2: the model or motion key
    uint32_t typeId = 0;                  // key word 3
    std::filesystem::path host;           // the mod's file
    std::string owner;                    // "item-add:firepot"
};

struct ApfSource {
    std::string id;                        // the mod's id
    std::filesystem::path directory;       // <mod>/files/oga2.apf; empty: none
    std::filesystem::path packsDirectory;  // <mod>/packs/oga2.apf; empty: none (step 3)
    std::vector<ApfStageFile> stageFiles;  // phase 5 step 2: the files of its extended stages
    std::vector<ApfStageFile> charaFiles;  // phase 6 step 2: the role files of its fighters (after the stage files)
    std::vector<ApfAliasRule> aliases;     // phase 6 step 2: the base files of its fighters under canonical names
    std::vector<ApfItemModel> itemModels;  // phase 9 step 6: the model and motion entries of its added items
    // Phase 9 step 13 (mods/status_look.h): pack edits the runtime made for the mod (its look models' rows of
    // battle/battle.pac), applied after its packs/oga2.apf/ edits.
    std::vector<PackEditFile> packEdits;
};

// A pack the composition rebuilt from pack edits (step 3).
struct ApfRebuiltPack {
    std::string path;               // "/buff/top_main.pac"
    std::vector<std::string> mods;  // whose rows applied, load order
    size_t operations = 0;
    uint64_t size = 0;
    uint64_t baseSize = 0;
    std::string baseOwner;          // "vanilla" (the archive's entry) or the id of the mod whose whole file it edits
    const char* stored = "";        // "written to the set's cache", "reused from the set's cache", "kept in memory"
};

// A bank whose slots the composition changed (step 4).
struct ApfComposedBank {
    std::string path;               // "/treasure/gallery_n.nxd"
    std::vector<std::string> mods;  // whose slot files or pack edits applied, in the order applied
    std::string baseOwner;          // "vanilla" (the archive's entry) or the id of the mod whose whole .nxd it is
    uint32_t slots = 0, baseSlots = 0, slotSize = 0;
    uint32_t replaced = 0, appended = 0, rebuilt = 0;
    uint64_t size = 0;
};

struct ApfComposeInput {
    std::string name = kApfName;            // the archive's file name, for the log and the report
    std::filesystem::path base;             // the host file of the archive the DVD layer serves
    std::string baseOwner = "vanilla";      // "vanilla", or the id of the mod whose whole file `base` is
    std::vector<ApfSource> sources;         // load order
    std::filesystem::path cacheDirectory;   // Cache/mods/<set-hash>; empty: the head stays in memory
    ApfLimits limits;
};

struct ApfComposeResult {
    enum class Head { None, Written, Reused, Memory };
    std::shared_ptr<ComposedFile> file;  // null: no mod file to serve, or refused
    std::vector<ArchiveEntry> entries;   // one per mod file served (and per rebuilt pack), by path, then load order
    std::vector<PackEdit> packEdits;     // the entry operations of the rebuilt packs, by pack, then load order
    std::vector<ApfRebuiltPack> packs;   // by path
    std::vector<ApfComposedBank> banks;  // by path (step 4)
    std::vector<ApfStageResult> stageFiles;  // phase 5 step 2: every stage file of the sources, in source order
    uint32_t itemPacks = 0;                  // phase 9 step 6: stage packs that got the item model entries
    uint32_t itemEntries = 0;                // ... and the entries added to each
    std::vector<ReportLine> report;
    bool refused = false;
    Head head = Head::None;
    uint32_t replaced = 0;     // entries whose final data comes from a mod
    uint32_t added = 0;
    uint32_t files = 0;        // in the composed table
    uint32_t directories = 0;
    uint64_t baseDataStart = 0;
    uint64_t dataStart = 0;    // the composed data area
    int walkDepth = 0;
};

ApfComposeResult ComposeApf(const ApfComposeInput& input);

// The E5 problems of a written table read back with the walk port: list size against the header's file count, path
// length and characters, duplicates, walk depth, file count. Empty when the table is good.
std::vector<std::string> ApfTableProblems(const fsm::WalkResult& walk, uint32_t headerFiles, const ApfLimits& limits);

const char* ApfHeadName(ApfComposeResult::Head head);

}  // namespace mods
