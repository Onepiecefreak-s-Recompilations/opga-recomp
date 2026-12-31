#pragma once

// Hidden content: content/remove.toml (mod system phase 2 step 6, docs/mod-system-phase2.md E7; design 7.3). Removing
// means hiding: the game's files, records and saves stay as they are.
//
//   # <mod>/content/remove.toml
//   menu_entries = ["top.card_collection", "grand_battle.training"]
//
// Phase 2 hides menu entries only. The ids are those of mods/menu_entries.h (menu.top, menu.grand_battle). The other
// keys of design 7.3 (characters, stages, adventure_events) come with their registries: each is a warning and ignored,
// like any other key. An id that names no entry is a report error and skipped; the mod's other ids apply. A file that
// does not parse, or whose menu_entries is not a list of strings, is an error and adds nothing.
//
// Merge is the union over the mods that are on, in load order: an entry is hidden when any mod hides it, and the
// report lists every mod that hides it. A union that hides every entry of a list is refused: a report error names the
// list and its mods, and that list stays as the game makes it (the cursor needs one entry to stand on).
//
// The parse and merge are pure C++ on files (the loader tests run them). mods::Boot (runtime/src/mods/boot.cpp) runs
// them before the Hook Hub freezes and, when something is hidden, subscribes the runtime-tier owner
// "runtime:hidden-content" to the list points: it removes the hidden ids, and the menu group's adapters
// (runtime/src/mods/points/menu.cpp) hide what was removed. The report's section "Hidden content" lists them.

#include "mods/report.h"

#include <filesystem>
#include <string>
#include <vector>

namespace mods::content {

inline constexpr const char* kContentFolder = "content";
inline constexpr const char* kRemoveFileName = "remove.toml";
inline constexpr const char* kHiddenContentOwner = "runtime:hidden-content";

// What one mod's remove.toml asks for, its ids checked.
struct RemoveRequest {
    std::string mod;
    std::vector<std::string> menuEntries;  // known ids, each once, in file order
};

// Parses the text of a remove.toml (`shown` names the file in messages). Problems go to `report` with the mod's id.
RemoveRequest ParseRemove(const std::string& text, const std::string& shown, const std::string& mod,
                          std::vector<ReportLine>& report);

// <modFolder>/content/remove.toml, when it exists; an empty request otherwise.
RemoveRequest CollectRemove(const std::filesystem::path& modFolder, const std::string& mod,
                            std::vector<ReportLine>& report);

// The union of the requests (load order), as HiddenEntry rows in list order and then the game's entry order. A list
// that would lose every entry is left out with a report error.
std::vector<HiddenEntry> MergeRemoves(const std::vector<RemoveRequest>& requests, std::vector<ReportLine>& report);

// The runtime side (runtime/src/mods/hidden_content.cpp; not in the pure tests): before the hub freezes, give the
// hidden entries to the list points as the owner "runtime:hidden-content" (nothing when `hidden` is empty). With
// OPGA_TEST_MENU_PROBE=1 also a runtime-tier menu.update subscriber "runtime:menu-probe" (tests only): each time the
// cursor of the main menu's or the Grand Battle menu's list stands on another slot it logs
// "[mods] menu probe <point> slot <k> id <entry id> state <s> help <word 0 of the slot's help text entry> record +0x15D8
// <hex> +0x1600 <hex>" (the 40 and 48 bytes of both entry lists of the current record, *(0x803F85F0)).
void SubscribeHiddenEntries(const std::vector<HiddenEntry>& hidden);
void SubscribeMenuProbe();

}  // namespace mods::content
