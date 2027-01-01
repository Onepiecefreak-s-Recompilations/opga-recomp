#pragma once

// Group ai of Appendix A.12: computer fighters (vault: entities/battle-flow-and-hud "CPU level: where the AI reads it",
// entities/training-mode, references/character-ids "The AI's record of a fighter"). Phase 3 step 8 (ai.level), phase 6
// step 10 (the four providers and the event of I8, docs/mod-system-phase6.md).
//
//   ai.level  filter  BattleParam::GetPlayerCpuLevel 8005A3F4(player): the word +0x7C + 4 * player of the battle
//                     parameter block *(0x803F85A0), 0 for a human, 1-4 for a CPU (-1 without a block). Every reader of
//                     the CPU level goes through it (AISystem::InitAiMan 8001FB68 copies it into AI work +0x1A and
//                     derives +0x1E; CharaAction::SetupFighter 80035F48 logs "[AI] P%d cpu level %d" from it; the VS
//                     screen, Battle::Setup and StepStartRoundCall read it too), so a filter on its result changes the
//                     level the AI uses and every place that shows it.
//
//                     The value is the CPU level 0-3, the game's own scale of the "[AI] P%d cpu level" line (the word
//                     less 1: SetupFighter's switch at 8003625C-80036310 logs 2 -> 1, 3 -> 2, 4 -> 3, and 1 -> 0). The
//                     filter runs only for a CPU player (a word of 1-4): a human (0) stays human and the -1 of no block
//                     is kept, so no subscriber can turn a player into a CPU. A result is kept within 0-3 (scripts: a
//                     result out of 0-3 is the script's error).
//
//                     AISystem::SetCpuLevel 8001F6B4 (Training's CPU behaviour, the Krieg armour) and SetupFighter
//                     return nothing; they are not filtered (docs/mod-system-phase3.md step 8, RQ).
//
// Script binding: ai.level (filter, integer 0-3), fields player (0 or 1).
//
// ---- Phase 6 step 10 (I8): the AI's decisions, keyed by fighter ----
//
// AI_MAN is the AI's record of a fighter, the pointer at fighter +0x1D8 (AISystem::InitAiMan 8001FB68 fills it): +4 the
// player slot, +8 the character id (a word), +0xC the AI's pad word (the buttons the steps press), +0x14 step flags, +0x18
// "is a CPU" (halfword), +0x1A the CPU level word (1-4), +0x20 the AI attack id (halfword), +0x30 the state CpuAI::Update
// 800177A0 switches on (0-0x1C, table 0x8032627C), +0x34 the step UpdateActionStep 80008BB0 switches on (0-0x1A, table
// 0x8032610C), +0x9C the fighter, +0x190 the requested mode and +0x192 the mode (halfwords).
//
// RQ6 (main.dol, 2027-01-01; docs/mod-system-phase6.md step 10 "As built"): the mode is per AI_MAN. AISystem::SetAiMode
// 8002000C(mode) stores mode in 0x803F7DF0 and the two per-slot pending words 0x803F7DF4 / 0x803F7DF8 and sets the two
// pending flags 0x803F7DFC / 0x803F7E00. AISystem::UpdateAiMan 80020564(fighter) (called for each fighter by
// UpdatePreAction at 80035748) runs AiStatus::Update 800073B4, then only while BattleParam::IsRoundInPlay 8005977C, AI_MAN
// != 0 and AI_MAN +0x18 != 0: for a set pending flag of its slot CpuAI::SetPendingMode 80019998 (+0x190 = the pending
// word; 800205C8) and the flag cleared, CpuAI::Update 800177A0 (800205E4), AiStatus::ApplyMashEscape 80006B1C. CpuAI::Update
// copies +0x190 into +0x192 at 80017C48 before its state switch; every mode test reads +0x192. InitAiMan sets both to 2
// (battle type 0) or 0 (CpuAI::SetMode 800199A0, 8001FCE4 / 8001FCF4); SetupFighter then asks SetAiMode for 1, 3-10 by
// BattleParam::GetAiMode 8005A3D0 (switch 80036318, table 0x80326CB4), Training's SetCpuBehavior 800A9448-800A9498 for 0
// or its own word.
//
// The reader of +0x20 (RQ6): CpuAI::SelectAttack 80010390(ai, opponent status, arg) and SelectChaseAttack 80010F4C(ai,
// opponent status) pick a pair, test CharaParam::HasActionEntry 800941A0(fighter, action), and on success write the AI
// attack id at +0x20, the next step at +0x34 (0xB, 0xE or 0x12), 0 at +0x14 and return 1. The steps turn the attack id
// into the pad word +0xC once +0x14 bit 0 is set: step 0xB (8000A234, table 0x803260E8) attacks 0-8 -> 0x8000, 0x8000,
// 0x20000, 0x28000, 0x20000, 0x28000, 0x20020, 0x8020, 0x28020; step 0xE (8000A308) attacks 0-4; step 0x12 (8000A538)
// its own cases; any other attack id gives up (step 0x16). The pairs (action, attack id, step) of the two pickers
// (r13-0x7FFC..-0x7FC0, 0x803F7DA4-0x803F7DE0, and immediates; kPairs in ai.cpp) are unique per (attack id, step).
//
//   ai.tick            event     after AISystem::UpdateAiMan 80020564 for a CPU fighter whose CpuAI::Update 800177A0 ran
//                                in that call (the round is in play); a read-only view of AI_MAN. A human fighter
//                                (AI_MAN +0x18 = 0) and the frames outside the round get none.
//   ai.choose_command  provider  CpuAI::SelectAttack 80010390 and CpuAI::SelectChaseAttack 80010F4C, keyed by the AI's
//                                fighter. The answer is a pair { attack, step } of kPairs, or { attack = -1 } for "no
//                                attack" (the picker returns 0); vanilla() runs the game's picker and returns its pick.
//                                An answer that is no pair, or whose action the fighter has no entry for (HasActionEntry),
//                                is the script's error: its mod's scripts stop and the game's pick runs.
//   ai.select_mode     provider  at the entry of CpuAI::Update 800177A0 (the call at 800205E4, after UpdateAiMan applied a
//                                pending mode), keyed by the fighter. vanilla() is the mode the game requests (+0x190, as
//                                the game last set it); the answer (0-10, the modes the game sets) is written to +0x190,
//                                which CpuAI::Update copies to +0x192 at once. SetAiMode itself writes globals for both
//                                slots, so it is not the key.
//   ai.choose_target   provider  AiPlan::ChooseTarget 8001E4C4(ai) and AiPlan::ChooseTargetAndAttack 8001EC98(ai), the
//                                fighter-specific plans (a jump table on AI_MAN +8, cmplwi 0x17 at 8001E50C / 8001EFC8;
//                                1: the plan set a target, 0: the caller runs its default plan, 8000F158). Keyed by the
//                                fighter; vanilla() runs the game's function. Runtime-tier wraps ("runtime:chara-base",
//                                always attached): for an extended fighter with a base the base body runs with AI_MAN +8
//                                set to the base's id for the length of the call, then restored (I11), so the fighter
//                                gets its base's case; its callees (the AiPlan target setters, AiStatus queries,
//                                CharaParam::IsChara9PartBit2Visible, rand) write no AI_MAN +8.
//
// Keys: a fighter's string id ("vanilla:luf", "<mod>:<name>"; a script key without "<mod>:" is its own mod's fighter).
// An extended fighter with a base takes its own provider, else its base's (as the stage switches of phase 5 H6).
// Without a provider and an extended fighter every wrap is the game's code.
//
// Script bindings: ai.tick (event), ai.choose_command, ai.select_mode, ai.choose_target (providers, string keys). Fields
// (read-only): player (0 or 1), fighter (the character id), fighter_id (its string id), base (the base's id, or the
// fighter's), level (0-3, the ai.level scale), mode (+0x192), step (+0x34), attack (+0x20), state (+0x30), pad (+0xC);
// ai.choose_command also chase (true for SelectChaseAttack), arg (SelectAttack's third argument, -1 for a chase) and
// opponent (the opponent's character id, AI status +0xAA); ai.select_mode also requested (the game's requested mode);
// ai.choose_target also plan (0 ChooseTarget, 1 ChooseTargetAndAttack).

#include "mods/hook_hub.h"

#include <cstdint>
#include <functional>
#include <string>

namespace mods::points::ai {

struct Level {
    uint32_t player;  // r3: 0 or 1
    int32_t word;     // the game's word (1-4)
};

extern FilterPoint<Level, int32_t> level;  // "ai.level"

// AI_MAN fields.
inline constexpr uint32_t kAiSlot = 0x4, kAiChara = 0x8, kAiPad = 0xC, kAiStepFlags = 0x14, kAiIsCpu = 0x18,
                          kAiLevel = 0x1A, kAiAttack = 0x20, kAiState = 0x30, kAiStep = 0x34, kAiFighter = 0x9C,
                          kAiModeRequest = 0x190, kAiMode = 0x192;
inline constexpr uint32_t kFighterAiMan = 0x1D8;  // fighter +0x1D8: the AI_MAN pointer

// What every AI point shows of AI_MAN (read when the point runs).
struct View {
    uint32_t player = 0;
    int32_t fighter = -1;      // AI_MAN +8
    std::string fighterId;     // its string id ("" without a router)
    int32_t base = -1;         // the base's id, or the fighter's
    int32_t level = -1;        // 0-3 (AI_MAN +0x1A less 1)
    int32_t mode = 0;          // +0x192
    int32_t step = 0;          // +0x34
    int32_t attack = 0;        // +0x20
    int32_t state = 0;         // +0x30
    uint32_t pad = 0;          // +0xC
    uint32_t ai = 0;           // AI_MAN (C++ subscribers only)
};

struct Tick : View {};

struct Command {
    int32_t attack = -1;  // -1: no attack (the picker returns 0)
    int32_t step = 0;     // 0xB, 0xE or 0x12
    friend bool operator==(const Command&, const Command&) = default;
};
struct ChooseCommand : View {
    bool chase = false;      // SelectChaseAttack
    int32_t arg = -1;        // SelectAttack's r5
    int32_t opponent = -1;   // the opponent status +0xAA (the opponent's character id)
};

struct SelectMode : View {
    int32_t requested = 0;   // the mode the game requests
};

struct ChooseTarget : View {
    int32_t plan = 0;        // 0 ChooseTarget 8001E4C4, 1 ChooseTargetAndAttack 8001EC98
};

extern EventPoint<Tick> tick;                                             // "ai.tick"
extern ProviderPoint<std::string, ChooseCommand, Command> choose_command;  // "ai.choose_command"
extern ProviderPoint<std::string, SelectMode, int32_t> select_mode;      // "ai.select_mode"
extern ProviderPoint<std::string, ChooseTarget, int32_t> choose_target;  // "ai.choose_target"

// A pair of the game's pickers: the action HasActionEntry tests, the AI attack id, the next step.
struct Pair {
    int32_t action;
    int32_t attack;
    int32_t step;
};
// The pair with this attack id and step, or null.
const Pair* FindPair(int32_t attack, int32_t step);

// How an AI call for a character id runs (the live character registry): the provider key whose chain runs (empty:
// none), the id the base body sees (-1: the id as it is) and the fighter's string id. mods::Boot sets the router;
// unset, every call runs the game's code as it is.
struct Route {
    std::string key;
    int32_t baseId = -1;
    std::string stringId;
};
using Router = std::function<Route(uint32_t id, const std::function<bool(const std::string&)>& provided)>;
void SetRouter(Router router);

// Per player, since the start (the chara probe prints them; docs/test-entry.md OPGA_TEST_CHARA_PROBE).
struct Counters {
    uint32_t targetCalls = 0;   // ChooseTarget / ChooseTargetAndAttack calls
    uint32_t targetSwaps = 0;   // of those, run with the base's id (I11)
    uint32_t targetHandled = 0; // of those, the ones that returned 1
    uint32_t commandAnswers = 0;  // ai.choose_command answers that replaced the game's pick
    uint32_t modeAnswers = 0;     // ai.select_mode answers that differed from the game's mode
};
const Counters& CountersOf(uint32_t player);

// The chara probe's trace of the target plans (OPGA_TEST_CHARA_PROBE, P189): after each ChooseTarget /
// ChooseTargetAndAttack call the player, the call's number (Counters::targetCalls as the call entered, from 1), the plan
// (0 ChooseTarget, 1 ChooseTargetAndAttack) and what the call returned (0 or 1, the answer of a provider included).
using TargetTrace = void (*)(uint32_t player, uint32_t call, int32_t plan, int32_t handled);
void SetTargetTrace(TargetTrace trace);

namespace detail {
void ResetAiForTesting();
}  // namespace detail

}  // namespace mods::points::ai
