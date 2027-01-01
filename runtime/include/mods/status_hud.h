#pragma once

// The runtime HUD layer for status and item-effect icons (mod system phase 9 step 14, docs/mod-system-phase9.md L6 and
// step 14): the pure part, with no hub and no guest memory, so opga_status_hud_tests links it alone. The points, the
// game-thread reader and the probe lines are mods/points/hud.{h,cpp}; the drawing is mods/status_hud_overlay.cpp.
//
// RQ11 (settled in step 14, Ghidra opga read-only and a windowed run): the game draws no status and no item-effect icon.
// SetItemEffectIcon 800B0520 writes pictures 0x27-0x2A to HUD block +0x34 + 2 slot and SetPlayerIconActive 800B0648 the
// status icon to +0x24-+0x30, and nothing reads those fields; the u16 list BtlWndChrMan::Draw 800AF9C4 draws at block
// +0x3C (X 0.4 + 0.03 i / 0.6 - 0.03 i, Y 0.15) is the win-mark list of SetWinMark 800B05A8. So this layer draws every
// icon a mod gives, vanilla entries included; a vanilla entry has no icon until a mod gives one.
//
// Content: `look.icon` of a [status] / [item_effect] table (mods/status_content.h, adds and edits alike), a PNG path
// relative to the mod's folder ("icons/drop.png"). The other `look` keys stay step 13's.
//
// Layout (fractions of the game's picture, the 512 x 480 grid of the fighter windows, vault entities/battle-flow-and-hud):
// one row per fighter under its skill gauges, right of the support portrait: centre y 0.205, centre x 0.13 + 0.04 i for
// player 1 and 0.87 - 0.04 i for player 2 (the game mirrors player 2's window, x' = 1 - x), each icon 0.035 of the
// picture's height square. Left to right (player 2: right to left, from the window's corner inward): the active statuses
// by their order byte (L2: one order over the vanilla and side arrays; ties by id), then the active item effects by id.

#include "mods/loader.h"
#include "mods/registry.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace mods::status_hud {

inline constexpr float kRowY = 0.205f;
inline constexpr float kFirstX = 0.13f;
inline constexpr float kStepX = 0.04f;
inline constexpr float kSize = 0.035f;

// One look.icon as read.
struct IconDecl {
    registry::Kind kind = registry::Kind::Status;   // Status or ItemEffect
    std::string stringId;                          // the entry it is for: "status-add:soaked", "vanilla:sword"
    std::string mod;
    std::filesystem::path file;                    // the PNG
    std::string written;                           // as written: "icons/drop.png"
    std::string shown;                             // "content/statuses/statuses.toml:7"
};

// The look.icon keys of one content file (`kind` Status or ItemEffect); `stem` is the file's name without .toml (an
// added entry's default name). Problems of look.icon are report errors of `mod`; a table without look.icon adds nothing.
std::vector<IconDecl> ParseIcons(std::string_view text, const std::string& shown, const std::filesystem::path& modFolder,
                                 const std::string& mod, registry::Kind kind, const std::string& stem,
                                 std::vector<ReportLine>& report);
// content/statuses/*.toml and content/item_effects/*.toml of one mod folder (kind, then file-name order).
std::vector<IconDecl> CollectIcons(const std::filesystem::path& modFolder, const std::string& mod,
                                   std::vector<ReportLine>& report);

// The pictures by string id: a later mod's icon for the same entry wins (load order). `exists` answers whether the live
// plan has the entry (a refused or unknown one gets a warning and no icon).
struct IconPlan {
    std::map<std::string, std::filesystem::path> status, effect;
    bool Empty() const { return status.empty() && effect.empty(); }
};
IconPlan PlanIcons(const std::vector<IconDecl>& declarations,
                   const std::function<bool(registry::Kind, const std::string&)>& exists, std::vector<ReportLine>& report);

// An icon to show for one fighter and where.
struct Shown {
    uint32_t player = 0;          // 0 or 1
    bool effect = false;          // an item effect (else a status)
    uint32_t id = 0;
    std::string stringId;
    uint32_t order = 0;           // a status's order byte (item effects: 0)
    std::string picture;          // the PNG (UTF-8 path); empty: not shown
};
struct Placed {
    Shown icon;
    float x = 0.0f, y = 0.0f;     // the centre, fractions of the picture
    float size = kSize;           // the side, a fraction of the picture's height
};
// The shown icons (those with a picture) of both fighters placed: statuses by order then id, then item effects by id.
std::vector<Placed> Layout(std::vector<Shown> shown);

}  // namespace mods::status_hud
