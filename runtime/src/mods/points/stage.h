#pragma once

// Group stage of Appendix A.13: stages (vault: entities/battle-flow-and-hud "Music" and "Where the track is handed
// on"). Phase 3 step 8.
//
//   stage.music  filter  the track Battle::StartStageBgm 8004E428 starts. StartStageBgm picks it (an adventure
//                        encounter's track, a battle type's, or the stage table's, tables.toml stage.music, which the
//                        game reads through its copy in mod RAM and the table schema stage.music edits there) and hands it on as r4 of BattleSound::PlayStream 800A7364(entry = battle work
//                        +0x41C, track); PlayStream only queues it (entry +0x14), and BattleSound::Update 800A7CDC plays
//                        it with LsStream::Play(track, 2, -1) at 800A85B8. So the point is a wrap of StartStageBgm that
//                        sets a scope flag and a wrap of PlayStream that filters r4 while the flag is set; PlayStream's
//                        other callers (Battle::PlayBgm 80052534, the secret attack 8004D148) are not filtered.
//
//                        StartStageBgm then stores the game's own track at battle work +0x490 ("already playing") and
//                        skips a site whose track +0x490 holds. The point leaves +0x490 alone, so the next round's call
//                        (StepRestartRoundFade 8004D64C) matches the game's pick again and the filtered track keeps
//                        playing; the filter runs only when the game starts a track (not at every round).
//
//                        The value is the stream id: 0x8000 + the oga_bgm.afs entry (bgm_tours is 0x80BF). Scripts may
//                        return 0x8000-0x9FFF (two-channel streams of oga_bgm.afs; 0xA000+ are eventeng.afs clips),
//                        or a sound cue id (phase 3 step 10, mods/sound_service.h): "<id>" of the script's mod,
//                        "<mod>:<id>" or "vanilla:<bgm name>", a music cue with an oga_bgm.afs stream (SetCueResolver).
//
// Script binding: stage.music (filter, integer track), fields type and stage (battle parameter +4 / +0x10).
//
// Phase 5 step 2 (docs/mod-system-phase5.md H6): two base-keyed stage switches, providers keyed by a stage's string id
// ("vanilla:arb_a", "<mod>:<name>"; a script key without "<mod>:" is its own mod's stage).
//
//   stage.light_color    provider  Battle::GetStageLightColor 8004BEA8(GXColor* out): the jump table on
//                                  BattleParam::GetStageId 8005A67C (battle parameter +0x10, read once at 8004BEBC;
//                                  cmplwi 0x20 at 8004BEC0, table 0x80329C3C, white past it) writes r, g, b, a; no callee.
//                                  The answer is 0xRRGGBBAA; scripts return { r, g, b, a } (0-255).
//   stage.damage_ignore  provider  StageObjHit::IsDamageIgnoredByStage 800F8280(obj, unused, hit): the jump table on
//                                  Stage::GetStageId 80060078 (StageMan *(0x803F85B0) +4, read once at 800F82A0;
//                                  cmplwi 0xE at 800F82A4, table 0x8033EA78); returns 1 to ignore the hit. Its callees
//                                  (StageObj::GetInfo 800CB2A8, HitContMan::GetObjectOwner 800587E8, StageObj::GetType
//                                  800C9260, BattleParam::GetBattleType 8005A6B4, StageObj::GetAttackIndex 800CA5FC)
//                                  read no stage id. Scripts return a boolean.
//
// Both sites are runtime-tier wraps ("runtime:stage-base", always attached: the registries are planned after the hub
// freezes). A call for a vanilla stage with no provider is the base body as it is. For an extended stage with a base
// the chain is the stage's own provider, else its base's (design: "an extended stage takes the provider of its base
// stage"), and vanilla() runs the base body with the id word the function reads (battle parameter +0x10, StageMan +4)
// set to the base's id for the length of the call, then restored, so an extended stage gets its base's case.

#include "mods/hook_hub.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mods::points::stage {

struct Music {
    int32_t type;   // battle parameter +4
    int32_t stage;  // battle parameter +0x10
};

extern FilterPoint<Music, uint32_t> music;  // "stage.music"

// Phase 5 step 2: the base-keyed switches.
struct LightColor {
    int32_t stage;       // the stage id the battle runs (battle parameter +0x10)
    int32_t base;        // its base's id for an extended stage, else the id
    std::string stageId; // its string id
};
struct DamageIgnore {
    int32_t stage;       // StageMan +4
    int32_t base;
    std::string stageId;
    uint32_t object;     // r3: the stage object
    uint32_t hit;        // r5: the hit
};
extern ProviderPoint<std::string, LightColor, uint32_t> light_color;  // "stage.light_color", 0xRRGGBBAA
extern ProviderPoint<std::string, DamageIgnore, bool> damage_ignore;  // "stage.damage_ignore"

// The providers keyed by a stage's string id, for the report ("stage.light_color (mod), stage.damage_ignore (mod)").
std::string ProvidersOf(const std::string& stringId);

// How a switch call for a stage id runs (mods/stage_content.h RouteFor over the live registries): the provider key
// whose chain runs (empty: none), the id the base body sees (-1: the id as it is) and the stage's string id. mods::Boot
// sets the router; unset, every call runs the base body as it is.
struct Route {
    std::string key;
    int32_t baseId = -1;
    std::string stringId;
};
using Router = std::function<Route(uint32_t id, const std::function<bool(const std::string&)>& provided)>;
void SetRouter(Router router);

// A cue id a script returns from stage.music -> its stream id, or nullopt with `why` (the script's error). mods::Boot
// sets the sound service's MusicStream; unset, a string result is refused.
using CueResolver = std::function<std::optional<uint32_t>(const std::string& mod, std::string_view text, std::string* why)>;
void SetCueResolver(CueResolver resolver);

// ---- Phase 5 step 10 (docs/mod-system-phase5.md H12, H13): random pools, round draws and the Training stage ----
//
//   stage.random_pool  list      PrjRoot::PickStage 80071848(root, entry) in modes 2 (RANDOM, bag root +0x1990) and 3
//                                (VARIOUS, bag root +0x1998); entry +0x7D0 the mode, +0x7CC the stage. Entries are the
//                                stages a draw may take: ids "vanilla:<code>" / "<mod>:<name>", entry = the stage id
//                                (the adapter resolves every item by its string id). Before the subscribers the list holds
//                                the open vanilla stages 0-0x13 (GetStageState 800758FC state 0 or 1, as the game) and
//                                the visible, open extended stages in registry order. Adds take any stage of the stage
//                                registry with a hook record (ids 0-0x13 and the added stages, hidden ones too); other ids
//                                are dropped with a note. The draw is mods/stage_pool.h (the game's bag rule over its
//                                word and a runtime bag, one rand() call). With no subscriber and no visible extended
//                                stage the base runs as it is; so does a pool left empty (a note). The only callers are
//                                BuildBattleParam 80070BB0 (every battle's first stage: Versus, Training, Arena, the
//                                Tournament's matches) and PickRoundStage 80070B04 (Versus VARIOUS between rounds), so
//                                the Tournament's VARIOUS draws from the same bag once per match.
//   stage.round_drawn  internal  Battle::PickNextStage 800524B0: stores PickRoundStage's stage at *(0x803F8590) +0x7AC
//                                (800524C8) and sets flag 0x800 of its word 0 only below 0x14 (800524D0); after the
//                                base the runtime sets the flag for an extended id (0x40-0x7F) too.
//   training.stage     filter    KSBattleMenu::ApplyExitSettings 801ADA80(block = the menu work, r30 = r3): for request
//                                10 (Training; cmpwi r31,0xA at 801ADB84) the base writes +0xE4 = 0xC (li r5,0xC
//                                801ADE9C, stw 801ADEB8), +0xE8 = 0 and reports ReportBattleResult 80072138(3, 10, block)
//                                at 801ADED8, which copies 0x104 bytes to root +0x8BC and 0x220 to root +0x9C0. After the
//                                base the filter gets 0xC; its answer goes to the block and both root copies (+0xE4). An
//                                answer that is no stage with a hook record (0-0x21 or an added stage) keeps 0xC (a
//                                note). Scripts return an id or a string id ("<mod>:<name>", a bare name of their mod).
struct Pool {
    int32_t mode;     // 2 RANDOM, 3 VARIOUS
    uint32_t root;    // PrjRoot work
};
using PoolList = ListPoint<Pool, uint32_t>;
extern PoolList random_pool;  // "stage.random_pool"

struct Training {
    int32_t vanilla;  // 0xC
};
extern FilterPoint<Training, uint32_t> training_stage;  // "training.stage"

// The stage registry as the pool and the filter need it; mods::Boot sets it from the live registries (unset: only the
// vanilla ids 0-0x13, and no string id resolves).
struct CatalogStage {
    uint32_t id = 0;
    std::string stringId;
    bool vanilla = true;
    bool visible = true;
    bool record = false;  // has a hook record (ids 0-0x21, every added stage)
};
using Catalog = std::function<std::vector<CatalogStage>()>;
void SetCatalog(Catalog catalog);

// training.stage for the test entry's Training block (mods/test_entry.h `training`): the filter's answer for `vanilla`
// with the adapter's check (an unknown answer keeps `vanilla`).
uint32_t TrainingStage(uint32_t vanilla);

namespace detail {
// Tests only: whether StartStageBgm is running (the scope of the filter).
bool InStageBgmForTesting();
}  // namespace detail

}  // namespace mods::points::stage
