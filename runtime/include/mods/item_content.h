#pragma once

// Battle items and hazards of mods (mod system phase 9 step 2, docs/mod-system-phase9.md L1, L7-L10 and step 2; design
// 12.8 item 4). The registries `item` and `hazard` (mods/registry.h, registries/item.toml and hazard.toml) hold the
// vanilla types; this module reads the mods' content files, refuses what cannot be an entry before the registry hands
// out ids, gives registry::Build plain declarations, and plans every entry's fields over the live registries (base,
// category, model file, the statuses its attacks and touch name); step 6 appends their type records and hit-type rows,
// the later steps run the rest.
//
// Content: content/items/*.toml and content/hazards/*.toml, adds and edits alike, one entry per [item] / [hazard] table
// or several in an array of tables ([[item]], in file order); files in name order. content/items/appear.toml is not an
// item file: it holds the appear lists' removals and the Training entry (phase 9 step 15, mods/item_appear.h).
//
//   [item]
//   id = "crate"                       # an added item "<mod>:crate" (default: the file's stem)
//   edit = "vanilla:toadstool"         # or: change an entry; not with id
//   hidden = true                      # an edit only: the entry is off (step 15 drops it from the appear lists)
//   category = "container"             # container (2), touch (3), coin (4), carried (5); a hazard: hazard (7);
//                                      #   default: the base's                                       (read in step 6)
//   base = "vanilla:box"               # a vanilla item or hazard whose record, rows and type-keyed code it shares
//                                      #   (L8); default by category: box, meat, coin_00, bat; fire_patch (hazards)
//   model = "models/crate.gmf"         # a .gmf in the mod, or "vanilla:<item>" (that item's model)   (step 6)
//   motion = "models/crate_00.gaf"     # a .gaf in the mod for the model (default: the base's motion) (step 6)
//   attacks = [{ set = 0, damage = 120, type = 8, status = "status-add:venom", reaction = 1 }]      (step 6)
//   touch = { heal = 0.2, gauge = 100, item_effect = "vanilla:sword", status = "status-add:soaked",
//             support = true, coins = 5 }                                                         (step 12)
//   ai = { kind = 4, flags = 0x88 }    # the AI entry's kind and flags (AiItem::Register)             (step 12)
//   use, life, uses, contents          # kept and listed; no step reads them yet (step 12 As built)
//   appear = [{ list = "B", stages = "all", weight = 0.08 }]                                       (step 15)
//   look = { ... }                                                                                 (step 13)
//
// Ids (L1, R11): items and hazards share 0x1300-0x1FFF, in load order, kept by string id in USA/ModSaves/ids.toml.
//
// Refusals (report errors, the entry is not declared): a base that is no vanilla item or hazard (a support, a fighter,
// an unknown name, a mod entry); an unknown category; an added entry with neither category nor base; an edit with id,
// or neither id nor edit in an array. Other problems drop the key: a model file that is missing or outside the mod
// (error: the base's model stays), a status or item effect a key names that is not in the registries (warning).
// A key no step reads yet is kept and listed in the report with the step that reads it.

#include "mods/registry.h"
#include "mods/report.h"
#include "mods/status_content.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mods::items {

// The record categories (+0xC of a type record) a content file names.
struct CategoryName {
    const char* name;
    uint32_t value;
};
inline constexpr CategoryName kCategories[] = {
    {"container", 2}, {"touch", 3}, {"coin", 4}, {"carried", 5}, {"hazard", 7},
};
std::optional<uint32_t> CategoryFromName(std::string_view name);
const char* CategoryText(uint32_t value);   // "container", or "category <n>"
// L8: the default base of a category ("vanilla:box" ...), kind the registry it is in.
std::optional<std::pair<registry::Kind, std::string>> DefaultBase(uint32_t category);

// The keys of [item] / [hazard] besides id, edit and hidden, with the step that reads them.
const std::vector<statuses::KeyRule>& KeysOf(registry::Kind kind);

struct Attack {
    std::optional<int64_t> set, damage, type, reaction, hitType;
    std::string status;          // a status string id (its hit type), as written
    int line = 0;
};

struct Touch {
    std::optional<double> heal;            // a fraction of max HP
    std::optional<int64_t> gauge, coins;
    std::string itemEffect, status;        // string ids, as written
    std::optional<bool> support;
    bool Set() const { return heal || gauge || coins || !itemEffect.empty() || !status.empty() || support; }
};

// Phase 9 step 12: `ai = { kind = 0-8, flags = <bits> }`, what AiItem::Register 8001A378 gives the object's AI entry
// (+0x10 the kind, +0xC |= flags; mods/item_behaviour.h), before the item.ai filter.
struct Ai {
    std::optional<int64_t> kind, flags;
    bool Set() const { return kind || flags; }
};

// Phase 9 step 15 (mods/item_appear.h L10): one row of `appear = [{ list = "A" | "B" | "C", stages = "all" | [...],
// weight = 0.08 }]`: the item goes into that list of appear entries 0 and 1 of the stages named (stage string ids,
// resolved by mods/item_appear.cpp; default "all").
struct AppearRow {
    char list = 'A';
    bool allStages = true;
    std::vector<std::string> stages;   // as written
    double weight = 0.0;               // above 0, at most 1
    std::string mod;                   // the mod whose file gave the row
    std::string file;
    int line = 0;
};

// One [item] / [hazard] table as read.
struct Declaration {
    registry::Kind kind = registry::Kind::Item;    // Item or Hazard
    std::string mod;
    std::string name;
    std::string edit;
    std::optional<bool> hidden;
    std::optional<uint32_t> category;
    std::string categoryText;
    std::string base;              // as written
    std::string model;             // as written: "models/crate.gmf" or "vanilla:<item>"
    std::filesystem::path modelHost;   // the file in the mod; empty: none or a vanilla model
    std::string motion;            // phase 9 step 6: as written, "models/crate_00.gaf"; empty: the base's
    std::filesystem::path motionHost;
    std::vector<Attack> attacks;
    Touch touch;
    Ai ai;                         // phase 9 step 12
    std::vector<AppearRow> appear; // phase 9 step 15
    std::vector<std::string> given;
    std::string file;
    int line = 0;
    std::string StringId() const { return edit.empty() ? mod + ":" + name : edit; }
};

// The entries of one content file; `folder` the mod folder (model paths are relative to it).
std::vector<Declaration> ParseFile(std::string_view text, const std::string& shown, const std::string& mod,
                                   registry::Kind kind, const std::string& stem, const std::filesystem::path& folder,
                                   std::vector<ReportLine>& report);
std::vector<Declaration> CollectContent(const std::filesystem::path& modFolder, const std::string& mod,
                                        std::vector<ReportLine>& report);

// The refusals that need no ids, over every mod's declarations in load order.
std::vector<Declaration> Screen(std::vector<Declaration> declarations, const registry::Set& vanilla,
                                std::vector<ReportLine>& report);
registry::Declaration ToRegistry(const Declaration& declaration);

// An entry of the item or hazard registry with its fields.
struct Entry {
    registry::Kind kind = registry::Kind::Item;
    uint32_t id = 0;
    std::string stringId, mod;
    bool vanilla = true, visible = true;
    uint32_t category = 0;
    registry::Kind baseKind = registry::Kind::Item;
    int64_t base = -1;                  // the base's type id; -1: none (a vanilla entry)
    std::string baseStringId;
    std::string model;                  // as written; "" = the base's
    std::filesystem::path modelHost;
    std::string motion;                 // phase 9 step 6: as written; "" = the base's
    std::filesystem::path motionHost;
    std::vector<Attack> attacks;
    std::vector<std::optional<uint32_t>> attackHitTypes;   // each attack's hit type (its status's, or its own)
    Touch touch;
    std::optional<uint32_t> touchStatus, touchEffect;      // ids
    Ai ai;                                                  // phase 9 step 12
    std::vector<AppearRow> appear;                          // phase 9 step 15: every mod's rows, in load order
    std::vector<std::string> given;
    std::vector<std::string> editedBy;
    std::string file;
};

struct Plan {
    std::vector<Entry> items;       // vanilla by id, then added
    std::vector<Entry> hazards;
    const Entry* Find(registry::Kind kind, std::string_view stringId) const;
};

Plan BuildPlan(const registry::Set& set, const statuses::Plan& statusPlan, const std::vector<Declaration>& declarations,
               std::vector<ReportLine>& report);
Plan& Live();

std::vector<StatusItemRow> Rows(const Plan& plan);
std::string FieldsText(const Entry& entry);

}  // namespace mods::items
