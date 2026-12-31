#pragma once

// Stable ids of the vanilla menu entries behind the `list` hook points menu.top and menu.grand_battle (mod system phase
// 2 step 6, docs/mod-system-phase2.md E7; design 7.3, 9.3, 12.1). Pure C++, header only: the menu group's adapters
// (runtime/src/mods/points/menu.cpp), the remove lists of content/remove.toml (mods/content_remove.h) and their tests
// share it.
//
// An entry id is "<prefix>.<name>"; the name's index is the entry's id in the game's work items (word +0 of each 0x2C
// item; vault entities/top-menu "The five entries", entities/grand-battle-menu "The six entries"):
//
//   menu.top           top.grand_adventure 0, top.grand_battle 1, top.treasure 2, top.card_collection 3, top.options 4
//   menu.grand_battle  grand_battle.versus 0, .arena 1, .tournament 2, .training 3, .records 4, .special_game 5
//
// Arrange turns what the list point's subscribers left into the order of the game's slots. The entries still in the
// list are shown, in the list's order; the entries a subscriber removed are hidden and go to the end in the game's
// order, so every id stays in the work exactly once and the count stays 5 / 6 (the red label is texture base + count
// + id). An entry the game's list does not have (a subscriber's Add) is ignored with a note: new entries need the mod
// screens of a later phase. A list with nothing left to show keeps the game's order, with a note (keptGame; the menu
// adapters also give the report a warning): the cursor's step over hidden items (ListMoveVertical 801C35F8) has no step
// limit.
//
// These rules hold after every subscriber of the point has edited the list, whatever its tier: the runtime-tier owner
// of content/remove.toml first, then the bundled mods, then the user mods' scripts in load order (phase 3 step 7, where
// scripts may remove and move entries but not add them: docs/mod-system-phase3.md F14).

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mods::menu_entries {

struct MenuList {
    const char* point;                 // the hook point, "menu.top"
    const char* prefix;                // the id prefix, "top"
    std::vector<const char*> names;    // by the game's entry id
    const char* page;                  // the vault page

    size_t Count() const { return names.size(); }
    std::string Id(uint32_t gameId) const {
        return gameId < names.size() ? std::string(prefix) + "." + names[gameId] : std::string();
    }
    // The game's id of "<prefix>.<name>", if it is an entry of this list.
    std::optional<uint32_t> GameId(std::string_view id) const {
        const size_t dot = std::string_view(prefix).size();
        if (id.size() <= dot + 1 || id.substr(0, dot) != prefix || id[dot] != '.') return std::nullopt;
        for (uint32_t i = 0; i < names.size(); ++i) {
            if (id.substr(dot + 1) == names[i]) return i;
        }
        return std::nullopt;
    }
};

inline const std::vector<MenuList>& Lists() {
    static const std::vector<MenuList> lists = {
        {"menu.top", "top", {"grand_adventure", "grand_battle", "treasure", "card_collection", "options"},
         "entities/top-menu"},
        {"menu.grand_battle", "grand_battle", {"versus", "arena", "tournament", "training", "records", "special_game"},
         "entities/grand-battle-menu"},
    };
    return lists;
}

inline const MenuList& TopList() { return Lists()[0]; }
inline const MenuList& GrandBattleList() { return Lists()[1]; }

// The list an entry id belongs to (by its prefix), or null.
inline const MenuList* ListOfEntry(std::string_view id) {
    for (const MenuList& list : Lists()) {
        if (list.GameId(id)) return &list;
    }
    return nullptr;
}

// Every entry id, list by list, for messages.
inline std::string KnownIds() {
    std::string text;
    for (const MenuList& list : Lists()) {
        for (uint32_t i = 0; i < list.Count(); ++i) text += (text.empty() ? "" : ", ") + list.Id(i);
    }
    return text;
}

// Whether the game's slots hold every id of the list once (the record's defaults, 80076610). A work that does not
// (a save edited by hand) is left as the game made it.
inline bool SlotsAreEntries(const MenuList& list, const std::vector<uint32_t>& slotIds) {
    if (slotIds.size() != list.Count()) return false;
    std::vector<bool> seen(list.Count(), false);
    for (const uint32_t id : slotIds) {
        if (id >= list.Count() || seen[id]) return false;
        seen[id] = true;
    }
    return true;
}

struct Arrangement {
    std::vector<uint32_t> ids;       // the game's id of each slot: the shown entries first, then the hidden ones
    size_t visible = 0;              // slots 0 .. visible - 1 are shown
    bool changed = false;            // differs from the game's slots
    bool keptGame = false;           // nothing was left to show, so the game's slots were kept
    std::vector<std::string> notes;  // what was ignored
};

// `slotIds`: the game's slots (SlotsAreEntries); `edited`: the ids the list point's subscribers left, in order.
inline Arrangement Arrange(const MenuList& list, const std::vector<uint32_t>& slotIds,
                           const std::vector<std::string>& edited) {
    Arrangement out;
    std::vector<bool> shown(list.Count(), false);
    for (const std::string& id : edited) {
        const std::optional<uint32_t> gameId = list.GameId(id);
        if (!gameId || std::find(slotIds.begin(), slotIds.end(), *gameId) == slotIds.end()) {
            out.notes.push_back(std::string("list ") + list.point + ": '" + id +
                                "' is not an entry of the game's list; new entries come with mod screens (ignored)");
            continue;
        }
        if (shown[*gameId]) continue;
        shown[*gameId] = true;
        out.ids.push_back(*gameId);
    }
    out.visible = out.ids.size();
    if (out.visible == 0) {
        out.notes.push_back(std::string("list ") + list.point +
                            ": every entry would be hidden; the game's list is kept");
        out.ids = slotIds;
        out.visible = slotIds.size();
        out.keptGame = true;
        return out;
    }
    for (const uint32_t id : slotIds) {
        if (!shown[id]) out.ids.push_back(id);
    }
    out.changed = out.ids != slotIds || out.visible != slotIds.size();
    return out;
}

// The help line's text table entry of a slot: word 0 is the picture number + 1 (KSMenuObj::HelpCreate 801C4D14 writes
// k + 1 for entry k, and picture k is the help line of entry id k), so a slot shows its entry's help.
inline uint32_t HelpWord(uint32_t gameId) { return gameId + 1; }

}  // namespace mods::menu_entries
