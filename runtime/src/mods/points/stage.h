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

namespace detail {
// Tests only: whether StartStageBgm is running (the scope of the filter).
bool InStageBgmForTesting();
}  // namespace detail

}  // namespace mods::points::stage
