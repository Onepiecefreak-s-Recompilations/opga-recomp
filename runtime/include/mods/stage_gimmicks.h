#pragma once

// Gimmicks: mod callbacks on stage object types (mod system phase 5 step 5, docs/mod-system-phase5.md H9; design 12.3
// level 3, A.13 stage.gimmick). A gimmick names an object type the loaded stage pack already has (a record of its
// .obj_typ, or a built-in row) and the stages it runs on; its init / exit / update / draw are providers of the points
// gimmick.init ... gimmick.draw keyed by the gimmick's string id ("<mod>:<name>"). Objects still come from the stage's
// own setup data (the .obj_reg records and the stage code that creates them); a script spawns nothing (H9).
//
//   content/stages/<name>/gimmicks.toml     the gimmicks of that added stage ("<mod>:<name>")
//   content/gimmicks/<file>.toml            stages = ["vanilla:brt_a", "<mod>:<name>", ...] for every gimmick of the file
//
//   [[gimmick]]
//   name = "wheel"      # the key of its providers: "<mod>:wheel"
//   type = 0x114        # the object type id (record +0x00 / type row +0x08)
//
// A callback gets a thunk only when a provider holds the gimmick's key on that point (so "the callbacks it has" are the
// providers the mod's scripts or C++ code give); the others keep the type's words.
//
// Registration (Ghidra opga, read-only, 2027-01-01; vault references/stage-setup-files "Gimmick object types"). The
// game registers a stage's callbacks with StageObjType::SetCallbacks 801252F4(type, init, exit, update, draw) from the
// stage's slot 0 Load (11 registration functions); SetCallbacks returns for type 0xFFFF, searches three arrays of
// 0xD0-byte rows in order, each a pointer and a count (0x803F8728 / 0x803F872C: the pack's .obj_typ rows and the 0x75
// built-in rows (tables.toml item.type_records) that LoadStageTable 80126070 appends; 0x803F8720 / 0x803F8724; 0x803F8718 / 0x803F871C,
// null-checked), takes the FIRST row whose +0x08 is the type (no variant test), stops at the first list that has it,
// and writes each non-null callback to row +0x50 / +0x54 / +0x58 / +0x5C. The runtime does the same writes right after
// the stage's slot 0 Load returned (the slot 0 thunk of mods/stage_slots.h, which every stage with a gimmick gets), so
// after the base's own calls (a mod's callback wins, logged and reported as replacing the stage's) and before any
// object is created. StageObj::Create 800D1F70 clones the row into the object (CloneToList 8012504C: type +t = object
// +0x10 + t), so an object carries the callbacks it was created with: record overrides (+0x74 / +0x78 / +0x7C / +0x8C)
// and a category entry (record +0x6C, StageObjType::GetCategoryEntry 801248A4) replace them, and a variant row that is
// not the first row of its id keeps its own words (both as in the game).
//
// The callbacks (object = obj, the 0x4D8-byte StageObj):
//   init    (obj, spawn record)  StageObj::Setup 800D1330 (bctrl 800D1D04); 0 destroys the object ("user not
//                                initialize"); a null word is skipped (so vanilla() of a type without init is 1)
//   exit    (obj)                StageObj::Deactivate 800D0FB4 (bctrl 800D10E4), once per Setup
//   update  (obj)                StageObj::Update 800CF630 (bctrl 800CFF50 or 800D05A0), every frame the task runs
//   draw    (obj)                StageObj::Draw 800CF090 (bctrl 800CF308), every frame it draws
// Object fields the context reads: +0x00 flags (0x40000000 set up, 0x80000000 destroyed), +0x18 type id, +0xE0 / +0xE4 /
// +0xE8 position (valid while obj +0x194 is 0), +0x350 state word.
//
// A thunk reached while another stage is loaded (a row of the second or third list keeps its words across loads) runs
// only the saved word (StageMan *(0x803F85B0) +4 is compared with the id the gimmick was registered for).

#include "guest_abi/cpu_context.h"
#include "mods/hook_hub.h"
#include "mods/loader.h"
#include "mods/tables.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mods::stage_gimmicks {

inline constexpr const char* kOwner = "runtime:stage-gimmicks";
inline constexpr uint32_t kCallbacks = 4;
inline constexpr uint32_t kTypeRowBytes = 0xD0;
inline constexpr uint32_t kTypeIdOffset = 0x08;
inline constexpr uint32_t kCallbackOffset = 0x50;  // + 4 * callback
inline constexpr uint32_t kStageManPtr = 0x803F85B0;

// New gimmick types (phase 5 step 6, RQ7; Ghidra opga read-only, 2027-01-01): a mod that adds a type record to a stage
// pack's .obj_typ (tools/objreg.mjs) gives it an id of 0xF80-0xFFF. No .obj_typ of the 64 stage packs (stage ids end at
// 0xF24), no built-in row (tables.toml item.type_records: 0x1000-0x1245), no common / shared row (0x203C-0x203E) and
// no tested constant uses that block, and ids below 0x1000 take the stage banks (RebaseResourceIndices 8012629C, cmplwi
// 0x1000 at 801262B8), so a copy of a stage type keeps its models. Items keep 0x1300-0x1FFF (phase 9). The runtime only
// names it in the log and report; any id works as long as the pack has its row.
inline constexpr uint32_t kNewTypeFirst = 0xF80;
inline constexpr uint32_t kNewTypeLast = 0xFFF;
inline constexpr bool IsNewType(uint32_t type) { return type >= kNewTypeFirst && type <= kNewTypeLast; }

enum Callback : uint32_t { Init = 0, Exit = 1, Update = 2, Draw = 3 };
const char* CallbackName(uint32_t callback);  // "init", "exit", "update", "draw"
const char* PointName(uint32_t callback);     // "gimmick.init" ... "gimmick.draw"

// One call of a callback.
struct Object {
    std::string gimmick;    // the key: "<mod>:<name>"
    std::string stage;      // the stage it was registered for
    uint32_t type = 0;
    uint32_t object = 0;    // r3
    uint32_t record = 0;    // init: r4, the spawn record (0x588 bytes)
    uint32_t flags = 0;     // object +0x00
    float x = 0, y = 0, z = 0;  // object +0xE0 / +0xE4 / +0xE8
    uint32_t state = 0;     // object +0x350
    CpuContext* cpu = nullptr;  // C++ providers only
};

// init returns the game's answer (0: the object is destroyed); vanilla() of a type without init returns 1.
using InitPoint = ProviderPoint<std::string, Object, int64_t>;
using CallPoint = ProviderPoint<std::string, Object, void>;
InitPoint& InitHook();
CallPoint& CallHook(uint32_t callback);  // Exit, Update, Draw; std::out_of_range for Init and past Draw

// One gimmick.
struct Gimmick {
    std::string key;                  // "<mod>:<name>"
    std::string mod;                  // the declaring mod (or a C++ owner)
    uint32_t type = 0;
    std::vector<std::string> stages;  // stage string ids
    std::string shown;                // where it was declared ("content/gimmicks/x.toml:4")
};

// The stage.gimmick API of A.13 for C++ owners (bundled mods): declares a gimmick before the Hook Hub freezes; its
// callbacks are providers of InitHook() / CallHook() on `gimmick.key`. False with `why` for a key declared twice, a
// type 0 or from 0xFFFF, or no stage.
bool Declare(Gimmick gimmick, std::string* why = nullptr);

// The gimmicks of one mod's folder (content/stages/*/gimmicks.toml and content/gimmicks/*.toml), declared. Problems are
// report lines of the mod.
void CollectMod(const std::filesystem::path& modFolder, const std::string& mod, std::vector<ReportLine>& report);
// Parses one file (tests; CollectMod reads the files): `stage` is the stage of a content/stages/<name>/gimmicks.toml,
// empty for content/gimmicks/ (its `stages` key is required then).
std::vector<Gimmick> ParseFile(std::string_view text, const std::string& shown, const std::string& mod,
                               const std::string& stage, std::vector<ReportLine>& report);

// The script bindings (mods::Boot, after points::BindAll).
void Bind();

// A stage string id -> its id in the live stage registry.
using Resolver = std::function<std::optional<uint32_t>(const std::string& stage)>;

// After the freeze (mods::Boot): the declared gimmicks, warnings for stages no registry entry names, for two gimmicks
// with one type on one stage (the later dropped), for a provider whose key no gimmick declares.
std::vector<ReportLine> Check(const Resolver& resolve);
const std::vector<Gimmick>& Declared();

// One (gimmick, callback) with a provider: its thunk (owner runtime:stage-gimmicks).
struct Installed {
    std::string gimmick;
    uint32_t callback = 0;
    uint32_t thunk = 0;
};
// Takes one thunk per provided callback of every usable gimmick and sets the slot 0 listener of mods/stage_slots.h for
// their stages (mods::Boot's FillTableCopies, before stage_slots::Install). Once per boot.
std::vector<Installed> Install(const Resolver& resolve, std::vector<std::string>& problems);

// The row SetCallbacks 801252F4 would write for `type`: (row address, list 1-3), or nullopt.
std::optional<std::pair<uint32_t, uint32_t>> FindTypeRow(const tables::GuestMemory& memory, uint32_t type);

// What a registration did (the slot 0 listener; tests call Register directly).
struct Registered {
    std::string gimmick;
    std::string stage;
    uint32_t type = 0;
    uint32_t row = 0;       // 0: the type has no row (nothing written)
    uint32_t list = 0;
    uint32_t callback = 0;
    uint32_t thunk = 0;
    uint32_t was = 0;       // the stage's word (vanilla() runs it); 0: the pack type had none
};
std::vector<Registered> Register(tables::GuestMemory& memory, const std::string& stage, uint32_t id);

// Where the first registration of each (gimmick, stage, callback) is reported (mods::Boot: RecordRuntimeLine), as a
// note: whether it replaces the stage's callback or adds one to a type without; a type with no row is a warning.
void SetReportSink(std::function<void(ReportLine)> sink);

// Calls and vanilla calls of a gimmick's callback since the boot.
struct Counts {
    uint64_t calls[kCallbacks] = {};
    uint64_t vanilla[kCallbacks] = {};
    uint64_t objects = 0;  // distinct objects its update saw
};
Counts CountsOf(const std::string& gimmick);

// OPGA_TEST_GIMMICK_PROBE=<type>[,<type>...] (tests only; stage_gimmicks_guest.cpp): at fight frame 60 (the test
// entry's anchor) one line per type with its row and four callback words. Subscribes before the freeze; nothing without
// the switch.
void ArmProbe();

namespace detail {
// The game build: Memory (stage_gimmicks_guest.cpp); the unit tests give their own.
tables::GuestMemory& GameMemory();
// Runs the guest function at `address` with the registers of `caller` and returns its r3 (OpgaGuest::Call).
uint32_t CallGame(uint32_t address, const CpuContext& caller);
// Tests only: the declarations, thunks, saved words and counts forgotten.
void ResetForTests();
}  // namespace detail

}  // namespace mods::stage_gimmicks
