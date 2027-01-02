#pragma once

// The hook points of the runtime (docs/mod-system-design.md 9.2 and Appendix A), one file per catalogue group:
// runtime/src/mods/points/<group>.cpp defines the group's points (mods/hook_hub.h) and the adapters of the wrap sites
// they are built on, and <group>.h declares the points and their contexts for subscribers (bundled mods, later the
// script host). A group's Bind function names each of its sites with HookHub::BindSite(site::<identifier>, ...);
// mods::Boot calls BindAll before the bundled mods subscribe. One adapter per site fires every point on that site and
// runs the game's code once (Sites::Base); a site shared by two groups (the sea map's idle state: adventure.map.idle
// and menu.update) has its adapter in one of them.
//
// Groups so far (phase 0: the points the bundled mods and the integrated fixes use; contexts still carry the call's
// CpuContext for the actions that call the game, design correction B3):
//   scene      A.1   scene.result, scene.change (8006D934, 80071DCC), frame (8007F4BC; phase 3 step 5)
//   input      A.2   input.pad_read (the PADRead HLE, no site)
//   menu       A.3   menu.top, menu.grand_battle (phase 2 step 6), menu.top.mode, menu.top.auto_save,
//                    menu.top.auto_save_test, menu.texture, menu.pause, menu.pause.input, menu.pause.selector,
//                    menu.update (17 screens); select.stages (A.4, 801C95CC; phase 5 step 8), select.characters
//                    (A.4, 801BD518 with 801BF874 and 801B7850; phase 6 step 6)
//   card       A.5   card.task.start, card.task.update, card.window, the action card.follow_up
//   battle     A.8   battle.tick, battle.damage, battle.hit_result, battle.clock, battle.start, battle.round_start,
//                    battle.ko, battle.end (phase 3 step 8)
//   fighter    A.9   fighter.hit_reaction
//   ai         A.12  ai.level (8005A3F4; phase 3 step 8), ai.tick, ai.select_mode, ai.choose_command, ai.choose_target
//                    (80020564, 800177A0, 80010390 / 80010F4C, 8001E4C4 / 8001EC98; phase 6 step 10)
//   stage      A.13  stage.music (8004E428, 800A7364; phase 3 step 8), stage.light_color, stage.damage_ignore (phase 5
//                    step 2), stage.random_pool (80071848), training.stage (801ADA80; phase 5 step 10)
//   adventure  A.14  adventure.map.idle, adventure.map.area_entered, adventure.map.exit, adventure.credits.scroll,
//                    adventure.credits.scroll_end, adventure.credits.end
//   gfx        A.16  gfx.outline, the action gfx.clear_color
//   heap       A.17  heap.alloc_failed (802BC2C4, 802BBEE4)
//   fighter    A.17  fighter.param_reset (800936B4, 8009333C; phase 9 step 1, mods/points/fighter_param.h)
//   hud        A.10  status.icon, item_effect.icon (providers, no site: the runtime HUD layer's battle.tick reader;
//                    phase 9 step 14, mods/points/hud.h; attached by mods::Boot, not by BindAll)
//   status     A.10  status.from_hit, status.applying, status.applied, status.ended, status.tick (phase 9 step 7,
//                    mods/points/status.h): fired by the status side block's runtime wraps, no site of their own;
//                    bound for scripts by points::BindStatus (mods::Boot), not by BindAll
//   item       A.11  item.callback.*, item.event, item.touch, item.use, item.pickup / picked_up, item.release, item.damage,
//                    item.break, item.ai (phase 9 step 12, mods/points/item.h: no adapters, the always-attached wraps of
//                    mods/item_behaviour_guest.cpp fire them; points::BindItem from mods::Boot, not BindAll)

namespace mods::points {

void BindScene();
void BindMenu();
void BindCard();
void BindBattle();
void BindFighter();
void BindAi();
void BindStage();
void BindAdventure();
void BindGfx();
void BindHeap();
void BindFighterParam();  // phase 9 step 1 (internal)

// Every group's Bind, in catalogue order (input has no site to bind).
inline void BindAll() {
    BindScene();
    BindMenu();
    BindCard();
    BindBattle();
    BindFighter();
    BindAi();
    BindStage();
    BindAdventure();
    BindGfx();
    BindHeap();
    BindFighterParam();
}

}  // namespace mods::points
