#pragma once

// Fighter special slots (docs/mod-system-phase6.md I12, step 11; design 12.3, A.11 fighter.special.*): the H7 pattern of
// phase 5's stage slots (mods/stage_slots.h) on the CharaSpecial table.
//
// The CharaSpecial table (tables.toml character.special_hooks, 0x803009D8 (tables: vanilla), 0xC bytes per id,
// relocated to mod RAM with a row per registry id, filled from the base) holds three code words per fighter: +0 Init, +4 Release, +8 Update (0 =
// none). Main.dol, Ghidra opga, read-only, 2027-01-01 (vault references/character-ids "File names built from the
// character code"):
//   CharaSpecial::Init    8008229C  lwz r0,0xC(r3) (fighter +0xC, the id), mulli 0xC, lwzx r12 (row +0), r4 = the table
//   CharaSpecial::Release 80082258  r4 = the row, lwz r12,4(r4)
//   CharaSpecial::Update  80082214  r4 = the row, lwz r12,8(r4)
// Each tests r12 for 0, calls it with r3 = the fighter (Chara) and r4 as above (bctrl), and uses no result; no bound is
// checked. Callers: SetupFighter (800365FC), ReleaseFighter (80035C04), UpdatePreAction (80035AAC, every frame).
// The vanilla words (main.dol): Usopp (3) Init 8008208C / Update 80082088, Crocodile (9) Init 800821D0 / Update
// 80082098, Mihawk (0xE) Init 8008207C / Update 8008204C; every other id and every Release word is 0.
//
// A provider needs no wrap site: for each (fighter, slot) that has one, Install takes a thunk (owner
// runtime:chara-special, mods/thunks.h) and writes its address into that word of the fighter's row in the copy, after
// FillTableCopies (so an extended fighter's row already holds its base's words) and before the first guest instruction.
// vanilla() runs the word the row held (the base's function for a based fighter) or nothing for 0 (the game tests 0
// itself). With no provider the copy is byte-identical to phase 4's.
//
// Providers are keyed by the fighter's string id ("vanilla:crc", "<mod>:<name>"), one per (fighter, slot), exclusive
// (a second one without override = true is the hub's HookError). A key writes its own row only: a provider keyed
// vanilla:crc does not reach a fighter based on Crocodile (that row keeps Crocodile's own words, copied by the fill).
//
// Script fields: fighter (the key), id, player (fighter +8: 0 P1, 1 P2), work (the fighter, r3), and frame (update: the
// Update calls since the fighter's Init, counted before the call). fighter.special.init / release must call vanilla()
// (Binding::vanillaRequired): the base's Init sets up what its Update and Release use.

#include "guest_abi/cpu_context.h"
#include "mods/hook_hub.h"
#include "mods/tables.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace mods::chara_special {

inline constexpr uint32_t kSlotCount = 3;
inline constexpr uint32_t kRowBytes = 0xC;
inline constexpr const char* kOwner = "runtime:chara-special";

enum Slot : uint32_t { Init = 0, Release = 1, Update = 2 };

// "fighter.special.init", "fighter.special.release", "fighter.special.update"; nullptr past kSlotCount.
const char* PointName(uint32_t slot);

// One call of a slot.
struct Call {
    std::string fighter;    // the key: the fighter's string id
    uint32_t id = 0;        // the row (the registry id)
    uint32_t work = 0;      // r3: the fighter (Chara)
    uint32_t row = 0;       // r4: the row (Release, Update) or the table (Init), as the game passes it
    uint32_t player = 0;    // fighter +8
    int64_t frame = 0;      // update: calls since the fighter's Init, counted before the call
    CpuContext* cpu = nullptr;  // C++ providers only
};

using SlotPoint = ProviderPoint<std::string, Call, void>;
SlotPoint& Point(uint32_t slot);  // std::out_of_range past kSlotCount

// The script bindings (mods::Boot, after points::BindAll).
void Bind();

// A fighter string id -> its id in the live character registry (nullopt: no such entry).
using Resolver = std::function<std::optional<uint32_t>(const std::string& fighter)>;

// The providers after the Hook Hub froze, one row per (key, slot); `problem` says why a key cannot be installed.
struct Planned {
    std::string fighter;
    uint32_t slot = 0;
    std::string owner;
    std::optional<uint32_t> id;
    std::string problem;
};
std::vector<Planned> Plan(const Resolver& resolve);

struct Installed {
    std::string fighter;
    uint32_t id = 0;
    uint32_t slot = 0;
    std::string owner;
    uint32_t row = 0;    // guest address of the row in the copy
    uint32_t thunk = 0;
    uint32_t word = 0;   // what the word held (vanilla() runs it; 0: nothing)
};
struct InstallResult {
    std::vector<Installed> installed;
    std::vector<std::string> problems;
};
// Writes a thunk into each provided word of the fighter's row (`copy` + id * `stride`, `rows` rows). Once per boot.
InstallResult Install(tables::GuestMemory& memory, uint32_t copy, uint32_t rows, uint32_t stride, const Resolver& resolve);

// The written slots (for the battle.ko line of the game build).
std::vector<Installed> InstalledSlots();

// Per id: calls of each slot and how many ran the game's word (vanilla(), a 0 word counted as run).
struct Counts {
    uint64_t calls[kSlotCount] = {};
    uint64_t vanilla[kSlotCount] = {};
    uint64_t nonzero[kSlotCount] = {};  // of the vanilla() runs, those that called a word (not 0)
};
Counts CountsOf(uint32_t id);

// One line per fighter with a thunk: "<key> (<id>): init c/v/w, release c/v/w, update c/v/w (calls / vanilla / game word)".
std::vector<std::string> CountLines();
// Prints CountLines at each battle.ko as "[chara-special] ko: <line>" when OPGA_TEST_CHARA_PROBE is set (tests only;
// the game build, chara_special_guest.cpp). Called before the hub freezes.
void ArmKoLine();

namespace detail {
// Runs the guest function at `address` with the registers of `caller`; the game build: guest_call.h
// (chara_special_guest.cpp), the unit tests their own.
void CallGame(uint32_t address, const CpuContext& caller);
bool ReadWord(uint32_t address, uint32_t& value);
void ResetForTests();
}  // namespace detail

}  // namespace mods::chara_special
