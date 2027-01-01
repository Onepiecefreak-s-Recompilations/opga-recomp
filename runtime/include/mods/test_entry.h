#pragma once

// Direct test entry (tests only; docs/test-entry.md). Two switches let a game check start at the scene it tests instead
// of walking the menus with a pad route, and end a battle when it has seen what it needs:
//
//   OPGA_TEST_ENTER=<scene>[:key=value,...]
//     When the first menu scene ends (the autoload, KSAutoLoad::Destroy 8016EAA4, result 0 or the quick start's pass-on),
//     the runtime-tier owner "runtime:test-entry" puts the game where the menus would have put it, through the game's
//     own scene router PrjRoot::UpdateSceneManager 8006D934 (scene.result) and StartNextScene 80071DCC:
//       versus          the Versus battle: the Grand Battle menu's settings block (root work +0x8BC, 0x104 bytes, as
//                       KSBattleMenu's destructor 801ADA80 fills it and PrjRoot::ReportBattleResult 80072138(3, 6)
//                       copies it) is written and the router gets result 6, so SetupMenuBattle 8007143C and
//                       BuildBattleParam 80070BB0 build the battle and queue (1, 0, param).
//       fighter_select  the same settings block, then the Versus character select (3, 8) (the scene a Versus battle
//                       returns to).
//       stage_select    the same as fighter_select; once the character select idles with its cursors on the grid
//                       (KSCharSelect work +0x39F74 = StateIdle 801BEC38, cursor +0x108 = UpdateActiveGrid 801B8B18, for
//                       30 frame points) the runtime writes what KSCharSelectCursor::HandleDecide 801B59AC writes when the
//                       last pick is made, and the game's own exit (StateMoveCursorsOut 801BF16C ... StateFinishAndExit
//                       801BEC3C) calls OnCharSelectDecided 801AE330, which opens the stage select (phase 5 step 8).
//       main_menu       the main menu (3, 6).
//       captain_select  the main menu; its anchor is set once the top menu takes input, so a pad press "+0.3:A" opens
//                       the Grand Adventure captain select by the game's own input. With reset=1 the runtime then
//                       decides on RESET once the captain list stopped (KSCapSel work +0x53C = 5, the latched A).
//       training        Training (phase 5 step 10): the block KSBattleMenu::ApplyExitSettings 801ADA80 leaves for request
//                       10 (+0 = 10, one win, no time limit, the CPU at level 1, stage 0xC mode 0), with the stage the
//                       filter training.stage answers, copied to root +0x8BC and +0x9C0 as ReportBattleResult(3, 10)
//                       does; the router gets result 10 (the case of 6: SetupMenuBattle makes series type 3, battle type
//                       0). Keys p1, p2, p1cpu, p2cpu, p1support, p2support, p1costume, p2costume; anchor as versus.
//       dump            changes nothing; logs the settings block each time the router gets a Grand Battle result
//                       (6-10), to record what the menus write.
//     Keys of versus / fighter_select / stage_select (the defaults are the mods-check battle route's: Luffy against the CPU's
//     Crocodile at CPU level 1 with support 0x12, one win, 60 s, random stage; the block equals the one the menus
//     wrote on that route, recorded with "dump"): p1, p2 (character ids, or string ids "vanilla:<code>" / "<mod>:<name>" of the registry: phase 6 step 1), p1cpu, p2cpu (0 human, 1-4),
//     p1support, p2support, p1costume, p2costume, wins (1-3), time (60, 99, 0 = none, 10, 30), stage (an id, an extended one
//     too: PickStage 80071848 hands mode 0's id on unchecked; the stage mode becomes 0, fixed), stage_mode (0 fixed, 2 random, 3 random each round), items (0-2), gauge (0-2).
//     Each entry logs "[test-entry] <scene> ..." when it is made. The pad script anchor (hle/opga/pad_script.h,
//     OPGA_PAD_SCRIPT "+seconds" presses) is set when the entered scene is up: for versus at the first battle.tick with
//     the round running (parameter +0x180 bit 1), for fighter_select and main_menu at the scene.change that queues them, for stage_select when the stage select
//     takes input (its state 801C9CCC, menu.update).
//
//   OPGA_TEST_FORCE=<action>@<condition>[;...]
//     ko:p1 / ko:p2   knocks the fighter out through the game's own damage call: CharaParam::ChangeHp 80092F88(cp,
//                     -max HP, 0, 0, 0) on fighter *(0x803F7E18 + 4i) +0x1E8, so battle.damage sees it and
//                     BattleMain::CheckKnockout 800A2958 ends the round as after any lethal hit (battle.ko, then
//                     battle.end when the wins are reached). Once per round and player.
//     esoteric:p1 / esoteric:p2  (P192) starts the side's Secret Attack as a landed Secret hit does: the gauge filled
//                     (CharaParam::AddSkillCharges 800928F8(cp, 3)), then Battle::StartSecretAttack 8004D1F8(fighter +8).
//                     Once a run.
//     Conditions, counted from the fight anchor: frames=N (battle.tick calls with the round running), p1hits=N /
//     p2hits=N (damage calls with a negative amount on that player). The first entry whose condition holds acts.
//
// Without the switches nothing subscribes and the game runs as it always does.

namespace mods::test_entry {

// Reads the switches and subscribes (before the Hook Hub freezes, mods::Boot). Does nothing without them.
void Arm();

}  // namespace mods::test_entry
