#pragma once

// Group adventure of Appendix A.14: the Grand Adventure sea map and the credits (vault: entities/adventure-map,
// entities/grand-adventure, entities/main-dol-layout, entities/top-menu).
//
//   adventure.map.idle            event  KSAdventureMap::UpdateFreeSail 801A4AE4(work): each frame the sea map's idle
//                                        state runs, before anything else of that frame. Context `reason`: what
//                                        brought the map here since the last idle frame: battle (map scenes 0xF /
//                                        0x10 come back through KSAdventureMap::SetBattleResult 801A68F0), area (the
//                                        area load 801A2240; a battle not yet seen stays battle) or none. Action
//                                        Hold(): the map takes no input this frame; the idle state and the frame's
//                                        menu.update are skipped (adventure.map.save holds the map while its card
//                                        task runs). Bundled mods adventure-autosave, then mouse-menus (menu.update,
//                                        screen SeaMap).
//   adventure.map.area_entered    event  KSAdventureMap::UpdateLoadNextArea 801A2240(work), after each frame of the
//                                        load of the next area in the same map task (area at work +0x3AE15).
//   adventure.map.exit            event  KSAdventureMap::Exit 8019D378(work, exit), before the map closes.
//   adventure.credits.scroll      event  KSTopMenu::StateCreditsScroll 801CE2D4(menu), every frame of the staff roll,
//                                        before the scroll step; context: frame (+0x30), last frame 0x2A30. Action
//                                        Skip() (adventure.credits.skip): the frame becomes the last one, so this
//                                        frame's scroll step starts the fade-out 801C7590 and the next state, and the
//                                        unlock notices 801CDFA8 and the way back 801CE634 are those of a full run.
//   adventure.credits.scroll_end  event  after the scroll step that moved the top menu to its next state (+0x5318).
//   adventure.credits.end         event  KSTopMenu::StateOpenMainMenu 801CE634(menu) moved on (+0x5318) after a staff
//                                        roll: the notices were shown, the main menu is next.

#include "guest_abi/cpu_context.h"
#include "mods/hook_hub.h"

#include <cstdint>

namespace mods::points::adventure {

enum class Reason : uint8_t { None, Battle, Area };

struct MapIdle {
    CpuContext* cpu;
    uint32_t work;   // r3: KSAdventureMap work
    Reason reason;
    bool held = false;
    void Hold() { held = true; }
};

struct Map {
    CpuContext* cpu;
    uint32_t work;
};

struct CreditsScroll {
    CpuContext* cpu;
    uint32_t menu;   // r3: KSTopMenu work
    uint32_t frame;  // +0x30 before the step
    static constexpr uint32_t kLastFrame = 0x2A30;
    // adventure.credits.skip: the frame becomes kLastFrame.
    void Skip();
};

struct Credits {
    CpuContext* cpu;
    uint32_t menu;
};

extern EventPoint<MapIdle> mapIdle;              // "adventure.map.idle"
extern EventPoint<Map> mapAreaEntered;           // "adventure.map.area_entered"
extern EventPoint<Map> mapExit;                  // "adventure.map.exit"
extern EventPoint<CreditsScroll> creditsScroll;  // "adventure.credits.scroll"
extern EventPoint<Credits> creditsScrollEnd;     // "adventure.credits.scroll_end"
extern EventPoint<Credits> creditsEnd;           // "adventure.credits.end"

}  // namespace mods::points::adventure
