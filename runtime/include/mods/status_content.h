#pragma once

// Statuses and item effects of mods (mod system phase 9 step 2, docs/mod-system-phase9.md L1-L4 and step 2; design
// 12.8 items 1-3). The registries `status` and `item_effect` (mods/registry.h, registries/status.toml and
// item_effect.toml) hold the vanilla entries; this module reads the mods' content files, refuses what cannot be an
// entry before the registry hands out ids, gives registry::Build plain declarations, and plans every entry's fields
// over the live registries (the hit type of an added status now; the other fields are kept for the steps that run them).
//
// Content: content/statuses/*.toml and content/item_effects/*.toml, adds and edits alike, one entry per [status] /
// [item_effect] table or several in an array of tables ([[status]], in file order); files in name order.
//
//   [status]
//   id = "soaked"                      # an added status "<mod>:soaked" (default: the file's stem)
//   edit = "vanilla:burning"           # or: change an entry ("vanilla:<name>", "<mod>:<name>"); not with id
//   hidden = true                      # an edit only: the entry is off (step 4: Set refuses it, so its hit type,
//                                      #   rule word and contact stop)
//   duration = 300                     # frames, 0 = no time limit; an added status needs it      (read in step 4)
//   scaled_by_stat = true              # frames x GetDamageStatFactor(defender, 6)                 (step 4)
//   hit_type = 0x05                    # an added status only: one of the free vanilla hit types 4, 5, 0xB; default:
//                                      #   its own id (0x20-0xFF), L1                                 (assigned here)
//   tick = { percent = 1.0, interval = 30, can_ko = false }   # damage per interval, % of max HP    (step 4)
//   blocks = ["vanilla:burning"]       # statuses that cannot be set while this one is on           (step 4)
//   ends_on = ["vanilla:burning"]      # statuses whose set ends it ("water": step 10)              (step 4)
//   group = "storm"                    # an exclusive set, as 0xE-0x10                              (step 4)
//   speed = 0.5                        # move speed factor                                          (step 10)
//   input = { rotate = true, shuffle = true }  # the stick turned by -90, +90 or 180 degrees / the four face buttons
//                                      #   shuffled, as statuses 2 and 0xE (fighter +0x228 bits 4 / 0x80)   (step 10)
//   contact = true                     # passed on by a melee hit of attack class 9 / 10, as burning   (step 10)
//   cleansed = true                    # cleared by the cleanse (state command 0x35, fighter +0x64D8)  (step 10)
//   ai = { mirror = 4, mirror_22c = 0 } # bits ORed into fighter +0x228 / +0x22C while it is on (the CPU
//                                      #   copies them; the game's own readers act on them too)          (step 10)
//   look = { ... }, sound = { ... }    # tint, particles, model, icon; start / end cues            (steps 13, 14)
//
//   [item_effect]
//   id = "haste"
//   duration = 600                     # frames, 0 = no timer                                       (step 5)
//   acts_as = ["vanilla:shoes"]        # vanilla slots GetStatusValue answers 1 for while it is on (step 5)
//   mirror = 4                         # bits ORed into fighter +0x230 while it is on               (step 5)
//   group = "item"                     # "item": the exclusive group of slots 0-3 and 9            (step 5)
//   speed = 1.5, look = { ... }, sound = { ... }                                                     (steps 10, 13)
//
// Ids (L1): a status 0x20-0xFF, an item effect 0x10-0x3F, in load order, kept by string id in USA/ModSaves/ids.toml.
//
// Refusals (report errors, the entry is not declared): an added status without duration; a hit type that is not one
// of the free vanilla values 4, 5, 0xB (0, 0x13-0x1F and above 0xFF are no hit types, a vanilla status's value is its
// own, 0x20-0xFF are assigned) or that an earlier status took; an acts_as that names no vanilla item-effect slot; an
// edit of a read-only entry (vanilla:dizzy, vanilla:invincible); an edit with id, or neither id nor edit in an array;
// (P225) an added item effect whose mirror names 0x80 or 0x800, CharaAction::AttackMain's own bits of fighter +0x230
// (kAttackMirrorBits).
// Other problems drop the key with an error or a warning (a wrong type; a name in blocks / ends_on that is no status).
// A key no step reads yet is kept and listed in the report with the step that reads it.

#include "mods/registry.h"
#include "mods/report.h"
#include "mods/tables.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mods::statuses {

// The vanilla hit types no vanilla status has (ApplyStatusEffect's cases 4, 5 and 0xB join "no status", RQ8).
inline constexpr uint32_t kFreeVanillaHitTypes[] = {0x04, 0x05, 0x0B};
inline constexpr uint32_t kVanillaHitTypeLast = 0x12;      // the jump table's last case
inline constexpr uint32_t kExtendedHitTypeFirst = 0x20;    // 0x13-0x1F stay unassigned (L1)
// P225: the bits AttackMain 80032708 ORs into fighter +0x230 itself, 0x80 when a move uses the jewel (slot 3: 800328BC,
// 80032960, 800329F4) and 0x800 when move 0x15 uses slot 9 (800328FC); AttackExit 80032278 clears them and calls
// ClearStatus(3) / ClearStatus(9) (80032390 / 800323B0). An extended mirror naming one would let the runtime's
// MirrorBefore (mods/item_effects.h) take AttackMain's bit out again, so AttackExit would skip the ClearStatus and the
// untimed slot 3 would stay on: an added item effect may not name them.
inline constexpr uint32_t kAttackMirrorBits = 0x880;

// A key of a content file and the step of docs/mod-system-phase9.md that reads it (0: this step).
struct KeyRule {
    const char* key;
    int step;
};
// The keys of [status] / [item_effect] besides id, edit and hidden; nullptr for another kind.
const std::vector<KeyRule>& KeysOf(registry::Kind kind);

struct Tick {
    std::optional<double> percent;
    std::optional<int64_t> interval;
    std::optional<bool> canKo;
    bool Set() const { return percent || interval || canKo; }
    std::string Describe() const;   // "1% every 30, can_ko"
};

// One [status] / [item_effect] table as read.
struct Declaration {
    registry::Kind kind = registry::Kind::Status;   // Status or ItemEffect
    std::string mod;
    std::string name;              // an added entry's name
    std::string edit;              // an edit's target; empty: an added entry
    std::optional<bool> hidden;
    std::optional<int64_t> duration;
    std::optional<bool> scaledByStat;
    std::optional<uint32_t> hitType;
    Tick tick;
    std::optional<double> speed;
    std::vector<std::string> blocks, endsOn;
    std::string group;
    std::vector<std::string> actsAs;
    std::optional<uint32_t> mirror;
    // Phase 9 step 10: the behaviour keys of a status.
    std::optional<bool> rotate, shuffle, contact, cleansed;
    std::optional<uint32_t> aiMirror, aiMirror22c;
    std::vector<std::string> given;   // the keys given, in file order (hidden and the data keys)
    std::string file;                 // shown: "content/statuses/soaked.toml"
    int line = 0;
    std::string StringId() const { return edit.empty() ? mod + ":" + name : edit; }
};

// The entries of one content file (`kind` Status or ItemEffect); problems are report lines of `mod`.
std::vector<Declaration> ParseFile(std::string_view text, const std::string& shown, const std::string& mod,
                                   registry::Kind kind, const std::string& stem, std::vector<ReportLine>& report);
// content/statuses and content/item_effects of one mod folder, in kind then file-name order.
std::vector<Declaration> CollectContent(const std::filesystem::path& modFolder, const std::string& mod,
                                        std::vector<ReportLine>& report);

// The refusals that need no ids, over every mod's declarations in load order (`vanilla`: the registries without mod
// content): the kept declarations, in order.
std::vector<Declaration> Screen(std::vector<Declaration> declarations, const registry::Set& vanilla,
                                std::vector<ReportLine>& report);
registry::Declaration ToRegistry(const Declaration& declaration);

// An entry of the status or item_effect registry with its fields (vanilla values, then the edits in load order).
struct Entry {
    registry::Kind kind = registry::Kind::Status;
    uint32_t id = 0;
    std::string stringId, mod;
    bool vanilla = true, visible = true, readOnly = false;
    std::optional<uint32_t> hitType;     // a status's hit type (none: frozen, the read-only states)
    std::optional<int64_t> duration;
    bool scaledByStat = false;
    Tick tick;
    std::optional<double> speed;
    std::vector<uint32_t> blocks, endsOn;   // status ids
    std::vector<std::string> endsOnWords;   // "water"
    std::string group;                      // "item" for the vanilla item-effect group, "0xE-0x10" for the statuses'
    std::vector<uint32_t> actsAs;           // vanilla item-effect slots
    uint32_t mirror = 0;
    // Phase 9 step 10 (mods/status_behaviour.h): input, contact, cleansed and ai of a status.
    bool rotate = false, shuffle = false, contact = false, cleansed = false;
    uint32_t aiMirror = 0, aiMirror22c = 0;   // ai.mirror (fighter +0x228), ai.mirror_22c (+0x22C)
    bool timed = true;
    std::vector<std::string> given;         // keys given by the mods (an added entry's, then the edits')
    std::vector<std::string> editedBy;      // the mods whose edits changed it, in load order
    std::string file;
};

struct Plan {
    std::vector<Entry> statuses;      // by id: vanilla, then added
    std::vector<Entry> effects;
    const Entry* Find(registry::Kind kind, uint32_t id) const;
    const Entry* Find(registry::Kind kind, std::string_view stringId) const;
    // The hit type a status string id gives ("vanilla:burning" 1, "status-add:soaked" 0x20); nothing for a status
    // without one or an unknown name.
    std::optional<uint32_t> HitTypeOf(std::string_view stringId) const;
};

// The entries of the live registries with the declarations' fields (the declarations the registry took).
Plan BuildPlan(const registry::Set& set, const std::vector<Declaration>& declarations, std::vector<ReportLine>& report);
Plan& Live();

// The report's "Statuses and items" rows of the added and edited entries.
std::vector<StatusItemRow> Rows(const Plan& plan);
// The keys the mods gave, with their values and the step that reads them: "duration 300 (step 4); tick 1% every 30
// (step 4); blocks vanilla:burning (step 4)".
std::string FieldsText(const Plan& plan, const Entry& entry);

}  // namespace mods::statuses
