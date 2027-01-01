#pragma once

// Group fighter of Appendix A.9: fighters and movesets (vault: entities/battle-pause-menu-and-cheats).
//
//   fighter.hit_reaction  filter (phased)  CharaDamage::DamageMain 8003EA30(fighter): the hit-reaction state. When a
//                                          hit is pending (the byte at *(0x803F857C) without bit 0x40) it picks the
//                                          reaction +0x68F4 inline from +0x1FD8 (the attack's reaction), the flags
//                                          +0x22C, the three-hit counter s8 +0x2076[s8 +0x2075] and, in the air
//                                          (+0x2A8 & 0x40 clear), the knockback source +0x1FE8..+0x1FF0. A before half
//                                          may set those inputs, an after half put them back. Bundled mod cheats-menu.
//
// Phase 6 step 9 (docs/mod-system-phase6.md I7, I11; mods/chara_voices.h; vault references/character-ids "File names
// built from the character code" voices, references/moveset-files "_status.bin"):
//
//   fighter.voice  provider (key: fighter)  the line a fighter says. Keyed by the fighter's string id ("vanilla:luf",
//                  "<mod>:<name>"; a script key without "<mod>:" is its own mod's fighter). Seven runtime-tier wraps
//                  ("runtime:voices", always attached: the registries are planned after the hub freezes):
//                  - the line pickers PickIntroVoice 80098F8C and PickWinVoice 80099468 (kinds intro / win) and the four
//                    Grand Adventure pickers SetPhase 800217B8 tries first, PickIntroVoiceAdvSpecial 80098764,
//                    PickIntroVoiceAdv 8009891C, PickWinVoiceAdvSpecial 80098B44, PickWinVoiceAdv 80098CE0 (kinds
//                    intro_adventure_special, intro_adventure, win_adventure_special, win_adventure; not reached outside
//                    Grand Adventure, phase 7 checks them): s32 f(Fighter*), the answer goes to
//                    BattleSound::PlayVoiceStream 800A7154(fighter +0x6878, id) as it is (no offset, no 0xFFFF test);
//                  - the slot pick CharaParam::PickVoiceId 80091F68(CHARAPARAM = fighter +0x1E8, slot) (kind slot): its
//                    callers PlayVoice 80097834, PlayVoiceWithOption 800976F8 and DamageMain 8003EA30 add
//                    GetCharaSoundIdOffset 800AD41C(+0xC, +0x1C); PlayVoiceEntry5 80095EA0 (slot 5) does not. The
//                    caller is known by the return address (cpu->lr).
//                  The answer is the sound id as played (kNone 0xFFFF: no line); for a slot pick the adapter writes the
//                  answer minus the caller's offset (voices::Compensate), so a cue plays under its own id. Scripts
//                  answer an integer 0-0xFFFF or a cue id ("<id>", "<mod>:<id>", "vanilla:<name>").
//
//                  The chain of a call: the script providers of the fighter's key (else of its base's key: an extended
//                  fighter takes the providers of its base), then the fighter's voice set ([voices] of character.toml,
//                  mods/chara_voices.h; the content owner's provider), then the game's code. For an extended fighter
//                  with a base the line pickers' game code runs with fighter +0xC = the base's id for the length of the
//                  call, then restored (I11): each picker reads its own fighter's +0xC once (PickIntroVoice 80098FC4,
//                  PickWinVoice 800994E0) for the jump table; every other +0xC load is the opponent's
//                  (GetByPlayer(1 - fighter +8)); no callee writes the fighter or keeps it (RQ9). PickVoiceId reads only
//                  the fighter's _status.bin (its own pack's), so it needs no swap. A vanilla fighter with no provider
//                  and no voice set runs the game's code as it is.

#include "guest_abi/cpu_context.h"
#include "mods/hook_hub.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace mods::points::fighter {

struct HitReaction {
    CpuContext* cpu;
    uint32_t fighter;  // r3: the fighter (+8 player index, +0x1E8 CHARAPARAM)
};

extern PhasedFilterPoint<HitReaction> hitReaction;  // "fighter.hit_reaction"

// ---- phase 6 step 9: fighter.voice ----

struct Voice {
    uint32_t fighterObject = 0;  // the Chara
    int32_t player = 0;          // fighter +8
    int32_t fighter = 0;         // +0xC
    int32_t base = 0;            // the base's id of an extended fighter, else the id
    std::string fighterId;       // its string id
    int32_t opponent = -1;       // the other fighter's +0xC (-1: none)
    std::string opponentId;
    std::string opponentBaseId;  // the opponent's base's string id, or its own
    std::string kind;            // "intro", "win", "intro_adventure", ..., "slot"
    int32_t slot = -1;           // kind slot: 0-23
    std::string slotName;        // "attack", "hurt", ...
    std::string caller;          // kind slot: "PlayVoice", "PlayVoiceWithOption", "DamageMain", "PlayVoiceEntry5", "other"
};
extern ProviderPoint<std::string, Voice, uint32_t> voice;  // "fighter.voice"

// How a call for a character id runs (mods::Boot from the live registries and the voice plan): the provider key whose
// chain runs (empty: none), the base's id (-1: none), the string ids and whether the id has a voice set.
struct VoiceRoute {
    std::string key;
    int32_t baseId = -1;
    std::string stringId;
    std::string baseStringId;
    bool set = false;
};
using VoiceRouter = std::function<VoiceRoute(uint32_t id, const std::function<bool(const std::string&)>& provided)>;
void SetVoiceRouter(VoiceRouter router);

// The voice set's answer for a call (nullopt: the set has no line for it, the game's code runs). `random(n)` is the
// game's rand() % n.
using VoiceSetAnswer = std::function<std::optional<uint32_t>(const Voice& ctx, const std::function<uint32_t(uint32_t)>& random)>;
void SetVoiceSet(VoiceSetAnswer answer);

// A cue id a script answers -> the id as played (nullopt and `why`: the script's error).
using VoiceCueResolver = std::function<std::optional<uint32_t>(const std::string& mod, std::string_view text, std::string* why)>;
void SetVoiceCueResolver(VoiceCueResolver resolver);

// OPGA_TEST_CHARA_PROBE (mods/chara_probe.h): each pick is logged as a "[chara-probe] voice: ..." line.
void SetVoiceTrace(bool on);

}  // namespace mods::points::fighter
