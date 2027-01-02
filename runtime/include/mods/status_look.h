#pragma once

// The look of statuses and item effects (mod system phase 9 step 13, docs/mod-system-phase9.md L5 and step 13; design
// 12.8 item 3; vault entities/status-effects "Tint priority", "Effect resources"): a tint, particles on fighter parts,
// attached common models and start / end sounds for a status or item effect that has `look` / `sound` in its content
// (mods/status_content.h), or a `status.look` provider. The game's own looks stay the game's; a look adds to them.
//
// Game facts (Ghidra opga, read-only, 2027-01-02):
// - UpdatePreAction calls CharaStateFx::Update(fighter) at 80035A9C and CharaStateFx::UpdateTint(fighter) at 80035AA4,
//   every frame. UpdateTint 800822DC returns at once while BattleParam::TestFlags(0x10) 80059804; it keeps its mode in
//   the byte fighter +0x64DD (a frame counter u16 +0x64DA, the hit-flash latch u8 +0x64DC) and calls
//   Battle::FadeFighterTint 8004B9A8(player = *(fighter +8), u8 rgba[4]*, int frames) at 80082650 only when the mode
//   changed. Modes in order: 1 hit flash (fighter +0x234 bit 0), 2 CHARAPARAM +0x130 == 3, 3 / 4 status 0 with the
//   character byte +0x1A == 0 (alternating every 2 frames, frames 0), 6 status 2, 5 status 4, 7 status 1 / 6 (whichever
//   of 2, 4 and max(1, 6) has the highest order byte, frames 0x1E), else 0: Battle::GetStageLightColor 8004BEA8, whose
//   frame count depends on the previous mode (80082600-80082630): 0 after 1, 2 and 8 (`li r29,0` 80082630), 30 after
//   3-7 (`li r29,0x1e` 80082628), and after a mode above 8 none (`bge 80082634` at 80082624): r29 keeps what
//   CharaAction::UpdatePreAction left in it (`li r29,0` 80034E94 or the action's flags word, `lwz r29,0x10(r3)`
//   80034EA8). Modes 1 and 2 set r29 = 0 (800823CC, 80082408), 3 / 4 r29 = 0 (800824BC). While the hit flash's counter
//   +0x64DA is below 4, mode 1 writes 0 to +0x64DD (800823B8) and so sends the flash every frame. State command 0x36
//   writes 8 to +0x64DD (80028498; the next mode is sent again), ReleaseFighter writes 0 (80035BEC); IsField64ddClear
//   800937F4 (+0x64DD == 0) gates ResetFighterTint (8004BDF4), SetAliveFighterTint (8004BCD0) and ShowFighterHudPopup
//   (8005A948).
// - FadeFighterTint keeps, per player p, in the Battle work *(0x803F8590): the colour u32 +0x7E4 + 4p, steps s16[4]
//   +0x7EC + 8p, frames left +0x7FC + 4p, the TevMode +0x7B4 + 0x18p, enabled +0x804 + p (nothing happens while 0);
//   frames < 1 sets the colour at once (TevMode::Init, LibObjMan::SetEnvSlot10 on CharaParam::GetModel(p)) and frames
//   left 0; frames >= 1 stores the count as frames left and steps (colour - target) / frames (a count above 255, such as
//   a flags word 0x8000, gives steps 0 and the target at once); Battle::UpdateMain steps the fade (about 80051650).
// - BattleEffect slots are 0xDC-byte records the caller owns (prev +0, next +4 in the manager's list at *(0x803F8678)
//   +4; type +8: 1 particle, 2 model; flags +0xC: 0x20000 in use; handle +0x18). CreateParticle 8009E124(slot, bank,
//   index, Vec3* pos, Vec3* dir or 0, 0) -> slot or 0 (an active slot is released and made again); CreateModelDefault
//   8009DB3C(slot, model, -1, Vec3* pos, Vec3* rot, Vec3* scale) -> slot or 0; IsActive 8009C73C(slot) = +0xC & 0x20000;
//   SetSrt 8009C4A8(slot, pos, 0, 0) (0 keeps rotation and scale); SetPaused 8009C620(slot, bool); Release 8009C8CC(slot)
//   destroys the emitter / LibObj, unlinks and MemClears the slot. The game re-reads the part's position each frame
//   (CharaParam::GetPartPosition 8009440C(fighter, part, Vec3* out) -> bool) and calls SetSrt: nothing is attached.
//   BattleEffect::ReleaseAll 8009EA58 (battle end) and Destroy 800A0BCC release every linked slot, caller-owned ones
//   included. Bank 0x66 in a look is the fighter's own bank: GetPlayerEffectSlotBase 800986E4(player) = u32 at
//   0x803F9F58 + 4 player (0x66, 0x68; tables: vanilla).
//
// What the runtime does (status_look_guest.cpp; owner runtime:status-look):
//   particles, model  on status.fx_after (after CharaStateFx::Update): while the status is on, each particle / model
//                     slot (mod RAM) is made when it is not in use and moved to its part otherwise, paused as the game
//                     pauses its own (fighter +0x28 & 0x600, +0x2C lacking 0x4000000, +0x22C & 0x200000); released when
//                     it goes off. A model gets a rotation of the runtime's own sequence (the game's rand is untouched)
//                     and scale 1; "frozen" parts skip the character's list at *(cp) +0x2C as the game does.
//   sound             the start cue on the first frame a look is on, the end cue on the frame it goes off (the sound
//                     service, mods/sound_service.h; the cues of the mod that gave the sound).
//   tint              a runtime-tier handler of UpdateTint: after the game's body the look tints of the active statuses
//                     and item effects compete with the game's mode by priority (below); the winner is sent with
//                     FadeFighterTint (its fade when it starts, frames 0 for a flicker step or when the game has just
//                     sent its own colour). When it ends on a frame the game has sent its own mode (+0x64DD changed:
//                     a hit flash, burning), the game's colour and fade stand. Otherwise +0x64DD is set to a status
//                     mode the game did not pick (ResendMode: 7, 6 or 5), so UpdateTint sends its mode on the next
//                     frame by its own path with a defined frame count (GameFade: 30 back to the stage light, 30 to
//                     modes 5-7, 0 to 1-4); if the game picks that very mode, another one is written the frame after.
//   Priority: "none" 0 (only while the game has no tint, mode 0), "order" 1 (default: against modes 5-7 by the order
//   byte, newest wins; an item effect has order 0), "burning" 2 (over modes 3 / 4 too), "burst" 3 (over mode 2),
//   "flash" 4 (over the hit flash, mode 1). A tie with the game's mode keeps the game's tint except at rank 0 and a
//   newer order at rank 1. Among looks: the higher priority, then the newer order, then the lower id.
//
// Points (C++ owners; the Luau bindings are not built, as the icons of step 14):
//   status.tint   filter    after UpdateTint's game code: the tint to send (apply, colour, fade, the winner's string
//                           id); the context the player, the game's mode and its order. Asked only while a look with a
//                           tint is on or a subscriber exists.
//   status.look   provider  keyed by string id (a status or an item effect): the look used for one activation, asked
//                           on the frame it turns on; vanilla() the content's look.
//
// Mod models (L5): look.model = "models/<file>.gmf" (and look.motion = "<file>.gaf") takes a free common model number,
// 4, 8, 9, 0x2D, 0x2E in load order (a sixth is refused with a report error); the runtime adds a type 0x21 (0x22) entry
// "mod_e_<nn>.gmf" ("mod_em_<nn>.gaf") with key words [0x21 / 0x22, nn, 0, 0] to battle/battle.pac through the
// composed oga2.apf (BattleUnpac::UnpacModel 800AE830 binds key word 2 as the model number). A mod model is made only
// once the composition added its entry.

#include "mods/hook_hub.h"
#include "mods/pack_edit.h"
#include "mods/registry.h"
#include "mods/report.h"
#include "mods/status_content.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace mods::status_look {

inline constexpr const char* kOwner = "runtime:status-look";

// Game addresses (status_look_guest.cpp).
inline constexpr uint32_t kTintMode = 0x64DD;         // fighter: UpdateTint's mode byte
inline constexpr uint32_t kTintCounter = 0x64DA;      // fighter: UpdateTint's frame counter (u16)
// The Battle work *(0x803F8590): player p's fade frames left (+0x7FC + 4p) and enabled byte (+0x804 + p).
inline constexpr uint32_t kBattleWork = 0x803F8590, kWorkFadeFrames = 0x7FC, kWorkFadeEnabled = 0x804;
inline constexpr uint32_t kFrozenParts[20] = {0x10, 0x11, 0x12, 0x27, 0x13, 0x14, 0x15, 0x28, 0x16, 0x17,
                                              0x18, 0x29, 0x19, 0x1A, 0x1B, 0x2A, 0x1C, 0x1D, 0x1E, 0x2B};  // 0x80300C0C
inline constexpr uint32_t kDefaultModelPart = 0x11;   // the frozen shell's particle part (0x803F9CD4)

// The priority ranks of the game's tint modes (UpdateTint): 1 -> 4, 2 -> 3, 3 / 4 -> 2, 5 / 6 / 7 -> 1, else 0.
int RankOfMode(uint8_t mode);

// One status or item effect with a look (the plan's entry, or a string id a status.look provider holds).
struct Rule {
    registry::Kind kind = registry::Kind::Status;
    uint32_t id = 0;
    std::string stringId;
    std::string soundMod;     // the mod whose cues the sound names (the caller of sound::Registry::Find)
    statuses::Look look;      // the content's look (vanilla() of status.look)
};
struct Rules {
    std::vector<Rule> rules;
    bool live = false;        // a rule exists
    bool anyTint = false;     // a rule with a tint
};
// The rules of a plan: the entries whose look has anything but an icon, plus the entries named by `providerKeys`.
Rules FromPlan(const statuses::Plan& plan, const std::vector<std::string>& providerKeys = {});

// A look competing for the tint.
struct TintCandidate {
    size_t rule = 0;          // index into Rules::rules
    statuses::LookTint tint;
    uint32_t order = 0;       // the status's order byte (vanilla or side); 0 for an item effect
    uint32_t id = 0;
    bool effect = false;
};
// The winner among `on` against the game's mode (`gameOrder`: the order byte behind modes 5-7, else 0); nullopt when
// the game's tint stays.
std::optional<size_t> PickTint(const std::vector<TintCandidate>& on, uint8_t gameMode, uint32_t gameOrder);
// The mode written to +0x64DD when a look's tint ends and the game has not sent its own mode (and again while it has
// not): the first of 7, 6, 5 that is not `gameMode` and whose statuses are off (7: status 1 or 6, `on7`; 6: status 2,
// `on6`; 5: status 4, `on5`), else the first that is not `gameMode`. A previous mode of 3-7 gives UpdateTint's
// stage-light path `li r29,0x1e` (80082628); 5-7 are not picked without their status, and 3 / 4 (which alternate by
// themselves) are never written.
uint8_t ResendMode(uint8_t gameMode, bool on7, bool on6, bool on5);
// The frame count UpdateTint gives FadeFighterTint going from mode `prev` to `mode` (mode != prev): 30 for 5-7, 0 for
// 1-4; for 0, 0 after 1, 2 and 8 and 30 after 3-7; nullopt for 0 after a mode above 8 (UpdatePreAction's r29).
std::optional<int32_t> GameFade(uint8_t prev, uint8_t mode);
// The colour of a tint `framesOn` frames after it started (the flicker alternates every flicker_frames frames).
void TintColour(const statuses::LookTint& tint, uint32_t framesOn, uint8_t out[3]);

// The parts a look's model goes on (the frozen list, model_parts, or {0x11}), without those of `skip` (the
// character's list at *(cp) +0x2C, for "frozen").
std::vector<uint32_t> ModelParts(const statuses::Look& look, const std::vector<uint32_t>& skip = {});

// A mod model and the common model number it took.
struct ModelFile {
    std::string mod;
    std::string stringId;     // the entry whose look names it
    uint32_t number = 0;
    std::filesystem::path model, motion;   // absolute; motion may be empty
    std::string modelEntry, motionEntry;   // "mod_e_04.gmf", "mod_em_04.gaf"
};
// Gives the mod models of the plan their numbers (kFreeCommonModels in the plan's order; one number per file, so two
// looks naming the same file of one mod share it) and writes them into the entries' look.model; a sixth file is a
// report error and its look has no model.
std::vector<ModelFile> AssignModels(statuses::Plan& plan, std::vector<ReportLine>& report);
// The battle/battle.pac rows of the models, one PackEditFile per mod (load order): (mod, file).
std::vector<std::pair<std::string, PackEditFile>> PackEdits(const std::vector<ModelFile>& models);
inline constexpr const char* kBattlePack = "battle/battle.pac";

// ---- the game side (status_look_guest.cpp) ----

struct TintChoice {
    bool apply = false;
    uint8_t colour[3] = {0, 0, 0};
    int32_t fade = 0;
    std::string statusId;     // the winner ("" when a filter applies a tint of its own)
};
struct TintCtx {
    uint32_t fighter = 0;
    uint32_t player = 0;
    uint8_t gameMode = 0;     // +0x64DD after the game's code
    uint32_t gameOrder = 0;
};
struct LookCtx {
    uint32_t fighter = 0;
    uint32_t player = 0;
    registry::Kind kind = registry::Kind::Status;
    uint32_t id = 0;
    std::string stringId;
};
extern FilterPoint<TintCtx, TintChoice> tint;                          // "status.tint"
extern ProviderPoint<std::string, LookCtx, statuses::Look> look;      // "status.look"

// Boot: the UpdateTint handler, the status.fx_after / fighter.param_reset subscribers and the probe's lines (before the
// freeze).
void Attach();
// After statuses::BuildPlan (PlanRegistries): the models' numbers (into the plan) and the rules; logs them.
void Plan(statuses::Plan& plan, std::vector<ReportLine>& report);
// The models of the live plan (dvd.cpp composes them into oga2.apf) and the entries the composition added.
const std::vector<ModelFile>& LiveModels();
void ConfirmComposed(const std::vector<PackEdit>& edits);

}  // namespace mods::status_look
