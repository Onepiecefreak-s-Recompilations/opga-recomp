#pragma once

// Stage slot providers 0-5 (docs/mod-system-phase5.md H7, H8, step 3; design 12.3 level 2, A.13 stage.<slot>).
//
// A stage's hook record (tables.toml stage.hooks, the DOL's table with a relocated copy in mod RAM: word 0 the stage id,
// then 18 function words) is copied by Stage::ChangeStage 80064154 / Stage::Init 80064394 into StageMan *(0x803F85B0)
// +0x1C, and the game calls every slot from that copy. So a provider needs no wrap site: for each (stage, slot) that has
// one, Install takes a thunk (owner runtime:stage-slots, mods/thunks.h) and writes its address into that slot of the
// stage's record in the copy, after FillTableCopies and before the first guest instruction. A slot without a provider
// keeps its word: with no provider every record of the copy is byte-identical to phase 4's.
//
// The slots (Ghidra opga, read-only, 2027-01-01; vault references/stage-collision "Stage file slots and hook slots"). Every call is
// an unconditional lwz r12 / mtctr / bctrl: none of the six tests its word for 0, and none of the 34 vanilla records
// has a null word among slots 0-5 (the 34 records of the DOL's table read whole, 0xA18 bytes). A caller uses no result.
//   0 stage.load          (StageMan, StageMan +0x18 the unpack work)  Stage::Update 80062ABC state 9, once per load,
//                         after the collision callbacks are set and before the StageObj::Create loop
//   1 stage.init          (StageMan)  Stage::Update state 0xA, once (StageMan +8 flag 0x40000 guards it)
//   2 stage.handle_event  (StageMan, event)  1 from state 9 (after slot 0), 5 from Stage::BeginRound 8005D9B4 (only
//                         while flag 0x40000 is clear), 2-4, 6, 7 from the callers on vault entities/function-map
//   3 stage.exit          (StageMan)  Stage::UnloadContents 80063948 (while StageMan +8 flag 0x400000 is set), from
//                         Stage::Destroy 8006390C and Stage::Update state 7 80062D34
//   4 stage.update        (StageMan)  Stage::Update state 0xB, every frame, after the objects and effects
//   5 stage.draw          (StageMan)  DrawStageHook 80060A44 (lwz r12,0x34(r3) at 80060AC0; r3 = task +0x14 =
//                         StageMan) in the StageMan states its jump table 0x8033B74C allows
//
// Providers are keyed by the stage's string id ("vanilla:fsm_a", "<mod>:<name>"), one per (stage, slot), exclusive
// (a second one without override = true is the hub's HookError; with override the later mod wins, a report note). A
// provider keyed to a vanilla stage changes that stage's own record only: an extended stage based on it keeps the base's
// words in its record. `vanilla` runs the word the record held (the base's function) with the registers of the call
// (through guest_call.h); a null word does nothing (no vanilla record has one; an added stage's record is its base's).
//
// Script bindings (H8): all six; stage.load / stage.init / stage.exit must call vanilla() (Binding::vanillaRequired: a
// script that returns without it is the script's error, its mod's scripts stop and the game's function runs). Fields:
// stage (string id), id (the record's stage id), stage_man (guest address), and work (load), event (handle_event),
// frame (update and draw: the stage's Update calls since its Init).

#include "guest_abi/cpu_context.h"
#include "mods/hook_hub.h"
#include "mods/tables.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace mods::stage_slots {

inline constexpr uint32_t kSlotCount = 6;      // slots 0-5 (step 4 adds 6-17)
inline constexpr uint32_t kRecordWords = 19;   // word 0 the id, 18 slots
inline constexpr const char* kOwner = "runtime:stage-slots";

enum Slot : uint32_t { Load = 0, Init = 1, HandleEvent = 2, Exit = 3, Update = 4, Draw = 5 };

// "stage.load" ... "stage.draw"; nullptr past kSlotCount.
const char* PointName(uint32_t slot);

// One call of a slot.
struct Call {
    std::string stage;      // the key: the stage's string id
    uint32_t id = 0;        // word 0 of the record
    uint32_t stageMan = 0;  // r3
    uint32_t work = 0;      // stage.load: r4, the unpack work (StageMan +0x18)
    int32_t event = 0;      // stage.handle_event: r4
    int64_t frame = 0;      // stage.update / stage.draw: Update calls of the stage since its Init (counted before the call)
    CpuContext* cpu = nullptr;  // C++ providers only (scripts see the fields)
};

using SlotPoint = ProviderPoint<std::string, Call, void>;
// The six points, by slot ("stage.load" ... "stage.draw"). Slot past kSlotCount: std::out_of_range.
SlotPoint& Point(uint32_t slot);

// The script bindings (mods::Boot, after points::BindAll).
void Bind();

// Phase 5 step 5 (mods/stage_gimmicks.h H9): what runs right after a stage's slot 0 Load returned, inside the slot 0
// thunk (the gimmick registration), and the stages that need that thunk without a stage.load provider (their Plan row
// names kLoadListenerOwner). Set before Install (mods::Boot's FillTableCopies); an empty list clears it.
inline constexpr const char* kLoadListenerOwner = "runtime:stage-gimmicks";
using LoadListener = std::function<void(const Call& call)>;
void SetLoadListener(std::vector<std::string> stages, LoadListener listener);

// A stage string id -> its id in the live stage registry (nullopt: no such entry).
using Resolver = std::function<std::optional<uint32_t>(const std::string& stage)>;

// The providers after the Hook Hub froze, one row per (key, slot); `problem` says why a key cannot be installed (it
// names no stage). mods::Boot reports the problems (also under --mods-check).
struct Planned {
    std::string stage;
    uint32_t slot = 0;
    std::string owner;              // the mod whose provider runs first
    std::optional<uint32_t> id;
    std::string problem;
};
std::vector<Planned> Plan(const Resolver& resolve);

// A written slot.
struct Installed {
    std::string stage;
    uint32_t id = 0;
    uint32_t slot = 0;
    std::string owner;
    uint32_t record = 0;  // guest address of the record in the copy
    uint32_t thunk = 0;
    uint32_t word = 0;    // what the slot held (vanilla() runs it)
};
struct InstallResult {
    std::vector<Installed> installed;
    std::vector<std::string> problems;
};
// Writes a thunk into each provided slot of the stage's record in the copy (`copy`, `rows` records of `stride` bytes;
// the first record whose word 0 is the id, the search stopping at a negative word 0). Once per boot (FillTableCopies).
InstallResult Install(tables::GuestMemory& memory, uint32_t copy, uint32_t rows, uint32_t stride, const Resolver& resolve);

// What the thunks saw, per stage id: calls of each slot and how many of them ran the game's function.
struct Counts {
    uint64_t calls[kSlotCount] = {};
    uint64_t vanilla[kSlotCount] = {};
};
Counts CountsOf(uint32_t id);

namespace detail {
// Runs the guest function at `address` with the registers of `caller` (r3.. as the game passed them) and returns its
// r3. The game build: OpgaGuest::Call (stage_slots_guest.cpp); the unit tests give their own.
uint32_t CallGame(uint32_t address, const CpuContext& caller);
// Tests only: what Install wrote is forgotten and the thunks given back; the counts cleared.
void ResetForTests();
}  // namespace detail

}  // namespace mods::stage_slots
