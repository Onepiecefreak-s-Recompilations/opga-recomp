#pragma once

// Stage slot providers 0-17 (docs/mod-system-phase5.md H7, H8, steps 3 and 4; design 12.3 level 2, A.13 stage.<slot>).
//
// A stage's hook record (tables.toml stage.hooks, the DOL's table with a relocated copy in mod RAM: word 0 the stage id,
// then 18 function words) is copied by Stage::ChangeStage 80064154 / Stage::Init 80064394 into StageMan *(0x803F85B0)
// +0x1C (slot k at StageMan +0x20 + 4k), and the game calls or installs every slot from that copy. So a provider needs no
// wrap site: for each (stage, slot) that has one, Install takes a thunk (owner runtime:stage-slots, mods/thunks.h) and
// writes its address into that slot of the stage's record in the copy, after FillTableCopies and before the first guest
// instruction. A slot without a provider keeps its word: with no provider every record of the copy is byte-identical to
// phase 4's.
//
// Slots 0-5 (Ghidra opga, read-only, 2027-01-01; vault references/stage-collision "Hook slots 0-5"). Every call is an
// unconditional lwz r12 / mtctr / bctrl: none tests its word for 0, and none of the 34 vanilla records has a null word
// among slots 0-5. A caller uses no result.
//   0 stage.load          (StageMan, StageMan +0x18 the unpack work)  Stage::Update 80062ABC state 9, once per load
//   1 stage.init          (StageMan)  Stage::Update state 0xA, once (StageMan +8 flag 0x40000 guards it)
//   2 stage.handle_event  (StageMan, event)
//   3 stage.exit          (StageMan)  Stage::UnloadContents 80063948
//   4 stage.update        (StageMan)  Stage::Update state 0xB, every frame
//   5 stage.draw          (StageMan)  DrawStageHook 80060A44 (80060AC0)
//
// Slots 6-17 (step 4, RQ4 part 2; vault references/stage-collision "Hook slots 6-17: arguments, null defaults"). Slots
// 6-10 and 17 are installed into the root collision part in Stage::Update state 9 (80062D50-80062DF4, each word tested
// for 0 first: a null word leaves the part's default); 11 / 12 are handed to HitContMan by Battle::SetupStageAndOptions
// 8004FD14 (no null test there, the caller tests); 13-16 are read from StageMan when called. `vanilla()` runs the word
// the record held; for a null word it is what the game does without one (the default column).
//   slot  point                    args (as the game passes them)                    result   null default
//   6   stage.collision_alloc     (part, HitStage::AllocCallback 8013B000), once     -        nothing (never installed)
//   7   stage.collision_free      (part, FreeCallback 8013AFE0), HitStage::Destroy  -        nothing (Destroy skips it)
//   8   stage.collision_update    (root part), HitStage::Update 8013A4CC per frame  -        nothing (skipped)
//   9   stage.ground_query        (part, query, result) part +0xD4                  f1       GroundTestRecursive 801370C4
//   10  stage.line_query          (part, query, result) part +0xD8                  r3 0/1   LineTestRecursive 801325A0
//   11  stage.attack_contact      (node, body, hit part, attack, StageMan, previous) r3       the previous value (r8):
//                                 ProcessAttackCallbacks 80056500 (800565C0), r3 stored to the contact +0x1C
//                                                                                              the caller skips the call
//   12  stage.body_contact        (node, body, 0, 0, StageMan, 0), same (80056564)  -        nothing (skipped)
//   13  stage.push                (node, body, StageMan) Stage::ApplyForcesHook     -        nothing (skipped);
//                                 80060094 (800600D4), before ApplyPushForces 8005AB20        ApplyPushForces runs after
//   14  stage.fighter_late        (Chara +0x1F0 node, StageMan) Stage::CallHook58   r3       0 (no item)
//                                 8005D8D4 from Chara::LateUpdate 80022AE0; nonzero = an item node to pick up
//   15  stage.over_floor          (StageMan, float* position) IsPositionOverFloor   r3 bool  GetGroundAttribute 80136F2C(
//                                 8005FE80 (8005FEE4), ChooseEnemySpawnPoint                  GetStageCollision 80067104(),
//                                                                                              x, z) != 0x16
//   16  stage.slot16              no reader in main.dol (lgt / sp_sou return 0.0)   f1       0.0
//   17  stage.material_at         (part, mode; f1 x, f2 z) part +0xE4 through       r3 u16   GetAttributeRecursive 80136CB0
//                                 DispatchAttributeQuery 80136EE4
//
// Providers are keyed by the stage's string id ("vanilla:fsm_a", "<mod>:<name>"), one per (stage, slot), exclusive
// (a second one without override = true is the hub's HookError; with override the later mod wins, a report note). A
// provider keyed to a vanilla stage changes that stage's own record only.
//
// Script bindings (H8): slots 0-5 and 9-17; 6-8 are C++ only (they manage HitStage's own memory). stage.load / init /
// exit must call vanilla() (Binding::vanillaRequired). Fields: stage, id, stage_man and per slot (the Call members below;
// "w" = writable):
//   load: work; handle_event: event; update / draw: frame
//   ground_query: x y z (the query point), kind w, material w (the result's, refreshed by vanilla()); returns the height
//   line_query: x y z (start), dx dy dz (delta), hit_x hit_y hit_z w, material w (refreshed by vanilla()); returns hit
//   attack_contact: node, body, part, attack, previous, player; returns the value stored for the next call
//   body_contact: node, body, player
//   push: node, body, kind (node +8: 1 a fighter), player, x y z (the body's position), push_x push_y push_z w (added
//         to the body's push velocity, HitMove +0xB8, after the provider)
//   fighter_late: node, player; returns 0 or an item node (the game's answer)
//   over_floor: x y z; returns whether the position is over a floor
//   slot16: no field; returns a number (nothing calls it)
//   material_at: x z, mode, part; returns the material (0..0xFFFF, 0x16 = no floor)
// `player` is 1-4 when the node is a fighter's (*(0x803F7E18 + 4i) + 0x1F0), else 0.

#include "guest_abi/cpu_context.h"
#include "mods/hook_hub.h"
#include "mods/tables.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace mods::stage_slots {

inline constexpr uint32_t kSlotCount = 18;     // slots 0-17
inline constexpr uint32_t kRecordWords = 19;   // word 0 the id, 18 slots
inline constexpr const char* kOwner = "runtime:stage-slots";

enum Slot : uint32_t {
    Load = 0,
    Init = 1,
    HandleEvent = 2,
    Exit = 3,
    Update = 4,
    Draw = 5,
    CollisionAlloc = 6,
    CollisionFree = 7,
    CollisionUpdate = 8,
    GroundQuery = 9,
    LineQuery = 10,
    AttackContact = 11,
    BodyContact = 12,
    Push = 13,
    FighterLate = 14,
    OverFloor = 15,
    Slot16 = 16,
    MaterialAt = 17,
};

// What a slot's provider returns (the point type): nothing, a number (f1), a boolean (r3 0 / 1), an integer (r3).
enum class Result : uint8_t { None, Number, Boolean, Integer };
Result ResultOf(uint32_t slot);

// The null-slot defaults (Ghidra opga, RQ4 part 2).
inline constexpr uint32_t kGroundTestRecursive = 0x801370C4;
inline constexpr uint32_t kLineTestRecursive = 0x801325A0;
inline constexpr uint32_t kGetAttributeRecursive = 0x80136CB0;
inline constexpr uint32_t kGetStageCollision = 0x80067104;   // Hit::GetStageCollision() -> the root part
inline constexpr uint32_t kGetGroundAttribute = 0x80136F2C;  // HitStage::GetGroundAttribute(part; f1 x, f2 z)
inline constexpr uint32_t kFighters = 0x803F7E18;            // *(+4i): fighter i's Chara
inline constexpr uint32_t kNoMaterial = 0x16;

// "stage.load" ... "stage.material_at"; nullptr past kSlotCount.
const char* PointName(uint32_t slot);

// One call of a slot.
struct Call {
    std::string stage;      // the key: the stage's string id
    uint32_t id = 0;        // word 0 of the record
    uint32_t stageMan = 0;  // r3 (0-5, 15), r7 (11, 12), r5 (13), r4 (14); StageMan *(0x803F85B0) otherwise
    uint32_t work = 0;      // stage.load: r4, the unpack work (StageMan +0x18)
    int32_t event = 0;      // stage.handle_event: r4
    int64_t frame = 0;      // stage.update / stage.draw: Update calls of the stage since its Init (counted before the call)
    // 6-10, 17: the collision part (r3); 6 / 7: the allocator / free function (r4).
    uint32_t part = 0;
    uint32_t callback = 0;
    // 9, 10: the query and result blocks (r4, r5).
    uint32_t query = 0;
    uint32_t result = 0;
    // 9: the query point (query +4); 10: the segment start (query +4) and delta (query +0x10); 13: the body's position
    // (body +0x178); 15: the position (r4 +0 / +4 / +8); 17: x (f1) and z (f2).
    double x = 0, y = 0, z = 0;
    double dx = 0, dy = 0, dz = 0;
    // 9: result +0x1A kind, +0x1C material; 10: +0x1C material, +0 hit position. Writable; vanilla() refreshes them.
    uint32_t kind = 0;
    uint32_t material = 0;
    double hitX = 0, hitY = 0, hitZ = 0;
    // 17: the select mode (r4; 0 from GetGroundAttribute).
    uint32_t mode = 0;
    // 11-14: the HitContMan node (r3), its body (r4; 11, 12: node +0x10), 11: hit part (r5), attack data (r6), the
    // previous value (r8); 13: node +8 the kind; 11-14: the fighter 1-4 the node belongs to (0: none).
    uint32_t node = 0;
    uint32_t body = 0;
    uint32_t hitPart = 0;
    uint32_t attack = 0;
    uint32_t previous = 0;
    uint32_t nodeKind = 0;
    uint32_t player = 0;
    // 13: added to HitMove +0xB8 / +0xBC / +0xC0 (body +0x20 + 0xB8) after the provider (0: nothing added).
    double pushX = 0, pushY = 0, pushZ = 0;
    CpuContext* cpu = nullptr;  // C++ providers only (scripts see the fields)
};

using SlotPoint = ProviderPoint<std::string, Call, void>;
using NumberPoint = ProviderPoint<std::string, Call, double>;
using BooleanPoint = ProviderPoint<std::string, Call, bool>;
using IntegerPoint = ProviderPoint<std::string, Call, uint32_t>;
// The points by slot and result type. A slot of another result type (or past kSlotCount): std::out_of_range.
SlotPoint& Point(uint32_t slot);           // 0-8, 12, 13
NumberPoint& NumberSlot(uint32_t slot);    // 9, 16
BooleanPoint& BooleanSlot(uint32_t slot);  // 10, 15
IntegerPoint& IntegerSlot(uint32_t slot);  // 11, 14, 17

// The script bindings (mods::Boot, after points::BindAll): slots 0-5 and 9-17.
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
    uint32_t word = 0;    // what the slot held (vanilla() runs it; 0: the slot's null default)
};
struct InstallResult {
    std::vector<Installed> installed;
    std::vector<std::string> problems;
};
// Writes a thunk into each provided slot of the stage's record in the copy (`copy`, `rows` records of `stride` bytes;
// the first record whose word 0 is the id, the search stopping at a negative word 0). Once per boot (FillTableCopies).
InstallResult Install(tables::GuestMemory& memory, uint32_t copy, uint32_t rows, uint32_t stride, const Resolver& resolve);

// What the thunks saw, per stage id: calls of each slot and how many of them ran the game's function (or the default).
struct Counts {
    uint64_t calls[kSlotCount] = {};
    uint64_t vanilla[kSlotCount] = {};
};
Counts CountsOf(uint32_t id);

namespace detail {
// What a guest call left: r3 and f1.
struct GameResult {
    uint32_t r3 = 0;
    double f1 = 0;
};
// Runs the guest function at `address` with the registers of `caller` (r3.., f1.. as the game passed them or as the
// thunk set them) and returns its r3 and f1. The game build: guest_call.h (stage_slots_guest.cpp); the unit tests give
// their own.
GameResult CallGame(uint32_t address, const CpuContext& caller);
// Guest memory the thunks read and write (big-endian words; false when the address is not guest RAM). The game build:
// memory.h; the unit tests give their own.
bool ReadWord(uint32_t address, uint32_t& value);
bool WriteWord(uint32_t address, uint32_t value);
bool ReadHalf(uint32_t address, uint16_t& value);
bool WriteHalf(uint32_t address, uint16_t value);
// Tests only: what Install wrote is forgotten and the thunks given back; the counts cleared.
void ResetForTests();
}  // namespace detail

}  // namespace mods::stage_slots
