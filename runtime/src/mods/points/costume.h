#pragma once

// Group costume (A.9; docs/mod-system-phase6.md I5 and step 3, design 12.2.8): the hook points of the costume registry
// (mods/costumes.h). In step 3 no site reads them: the script API (opga.costume) and the probes ask, and steps 4-5 put
// the pickers and the row readers behind them. mods::Boot calls BindCostume (after BindAll) and SetBackend.
//
//   costume.list   list      the costumes a fighter offers, in order. Context: fighter (the character id), character
//                            (its string id). Before the subscribers the list is the plan's (mods/costumes.h: the
//                            vanilla ones, then each mod costume at its anchor); items are costume string ids, the
//                            entry the index. Adds take any costume of the same fighter by its string id (hidden by an
//                            earlier remove, or not: a repeated id is refused by the hub); another id is dropped with a
//                            note. `GetCostumeCount` 800737B8 is not a reader (design 12.2.8 Counts).
//   costume.owned  filter    whether a costume can be chosen. Context: fighter, character, costume (string id), index.
//                            Default: costumes::DefaultOwned (the record bits of GetCostumeFlags 80193574 for a slot,
//                            the mod save store for an index from 5 up, else the content's condition).
//   costume.label  provider  the list label, keyed by the costume's string id. Context: fighter, character, costume,
//                            index. Default: costumes::DefaultLabel ("vanilla:<index>" = eng_str.tpl <index>, "1P"-"5P",
//                            for a slot without a label; "<n>P" past the slots; else the label as written).
//   costume.logic  filter    the costume a costume-keyed test sees (step 4: the motion-script branch 0x21 through
//                            fighter.costume_branch, mods/costume_battle.h). Context: fighter, character, costume,
//                            index; the value a costume string id of the same fighter or of its base. Default: the
//                            costume's base (costumes::Costume::base), else itself. An answer that is no costume of the
//                            fighter or its base is dropped with a note (the default is used).
//   costume.unlock action    Unlock(costume): SetCostumeOwned 80075B5C(c, index, 1) through the guest for a slot (the
//                            extended record routes an extended fighter's row), the store of the costume's mod for the
//                            rest. From scripts it is queued to the next frame point (opga.costume.unlock).

#include "mods/costumes.h"
#include "mods/hook_hub.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace mods::points::costume {

struct ListCtx {
    int32_t fighter;        // the character id
    std::string character;  // "vanilla:luf"
};
using CostumeList = ListPoint<ListCtx, uint32_t>;
extern CostumeList list;  // "costume.list"

struct CostumeCtx {
    int32_t fighter;
    std::string character;
    std::string costume;    // "costume-add:sun-vest"
    int32_t index;
};
extern FilterPoint<CostumeCtx, bool> owned;                          // "costume.owned"
extern ProviderPoint<std::string, CostumeCtx, std::string> label;    // "costume.label"
extern FilterPoint<CostumeCtx, std::string> logic;                   // "costume.logic" (step 4)

// The backend of the defaults (mods::Boot: the guest record and the live store; tests: fakes).
void SetBackend(costumes::Backend backend);
const costumes::Backend& CurrentBackend();
// The product's backend (costume_guest.cpp): GetCostumeFlags / SetCostumeOwned through the guest from the current guest
// call (nothing without one) and save_store::Live().
costumes::Backend GuestBackend();

// The answers through the points, on the live plan (costumes::Live()).
// The fighter's costumes after costume.list (the plan's list when the point has no subscriber); an id that is no
// fighter gives an empty list.
std::vector<const costumes::Costume*> List(uint32_t fighter);
// costume.owned of a costume (false for an id that is no costume).
bool Owned(const costumes::Costume& costume);
// costume.label of a costume.
std::string Label(const costumes::Costume& costume);
// costume.unlock.
costumes::UnlockResult Unlock(const costumes::Costume& costume);
// costume.logic of a costume: the costume its costume-keyed tests see (never null: the default when the answer is no
// costume of the fighter or its base).
const costumes::Costume* Logic(const costumes::Costume& costume);

// The providers keyed by a costume, for the report ("costume.label (mod)"), after the freeze.
std::string ProvidersOf(const std::string& stringId);

}  // namespace mods::points::costume

namespace mods::points {
// The script bindings of the group (costume.list, costume.owned, costume.label) and the guest backend's defaults.
void BindCostume();
}  // namespace mods::points
