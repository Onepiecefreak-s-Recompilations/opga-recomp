// The hook point groups of the bundled mods (runtime/src/mods/points/*.cpp, docs/mod-system-phase0.md step 9) on the
// Hook Hub and the site layer, against a fake function registry and guest call on real guest memory (MEM1): each
// group's adapter fires its points around the game's code as its header says, the actions (card.follow_up,
// gfx.clear_color, adventure.credits.skip, Hold, ReplaceFrame) do what they promise, and a ported bundled mod
// (model-outline) turned off by --disable-mod leaves its site to the game's code.
#include "mod_points_harness.h"
#include "mods/points/fighter_param.h"

namespace {

// ------------------------------------------------------------------------------------------------------------ scene

void Scene() {
    std::vector<uint32_t> seen;
    Boot([&](OwnerId owner) {
        points::scene::result.Subscribe(owner, [&](points::scene::Result& end) {
            seen.push_back(end.branch);
            if (end.branch == 0x40 && end.result == 0) end.result = 3;
        }, nullptr);
        points::scene::change.Subscribe(owner, [&](points::scene::Result& end) { seen.push_back(100 + end.result); });
    });
    g_bodyHooks[0x8006D934u] = [](CpuContext* cpu) { g_log.push_back("router r5=" + std::to_string(cpu->gpr[5])); };
    Memory::Write8(0x81000000u + 0xA, 0x40);
    CpuContext cpu = NewCpu();
    cpu.gpr[3] = 0x80400000u;
    cpu.gpr[4] = 0x81000000u;
    cpu.gpr[5] = 0;
    Check(Call(0x8006D934u, cpu), "scene: 8006D934 registered");
    Check(Logged("router r5=3"), "scene.result: a before half changes the result the router sees");
    Check(seen.size() == 2 && seen[0] == 0x40 && seen[1] == 103, "scene.result then scene.change, with the branch byte");
    cpu.gpr[4] = 0;  // no child: branch 0
    cpu.gpr[5] = 0;
    g_log.clear();
    Call(0x8006D934u, cpu);
    Check(Logged("router r5=0"), "scene.result: no child, no branch, the result stays");
}

// scene.change's from / to (the ring entry at the read index after the router) and the frame point (phase 3 step 5).
void SceneRingAndFrame() {
    std::vector<std::string> seen;
    Boot([&](OwnerId owner) {
        points::scene::change.Subscribe(owner, [&](points::scene::Result& end) {
            seen.push_back("change from " + (end.hasFrom ? std::to_string(end.from.type) + ":" + std::to_string(end.from.sub)
                                                         : std::string("?")) +
                           " to " + std::to_string(end.to.type) + ":" + std::to_string(end.to.sub) + ":" +
                           std::to_string(end.to.arg));
        });
        points::scene::frame.Subscribe(owner, [&](points::scene::Frame& frame) {
            g_log.push_back("frame " + std::to_string(frame.number));
        });
    });
    const uint32_t root = 0x80400000u;
    // The router queues (3, 7, 9) at ring slot 2, the read index.
    g_bodyHooks[0x8006D934u] = [root](CpuContext*) {
        Memory::Write32(root + 4, 2);
        Memory::Write32(root + 0xC + 24, 3);
        Memory::Write32(root + 0xC + 28, 7);
        Memory::Write32(root + 0xC + 32, 9);
    };
    CpuContext cpu = NewCpu();
    cpu.gpr[3] = root;
    Call(0x8006D934u, cpu);
    // Then nothing is queued: an empty slot is (3, 0, 0).
    g_bodyHooks[0x8006D934u] = [root](CpuContext*) { Memory::Write32(root + 4, 3); };
    Call(0x8006D934u, cpu);
    Check(seen.size() == 2 && seen[0] == "change from ? to 3:7:9" && seen[1] == "change from 3:7 to 3:0:0",
          "scene.change: to is the next ring message, from the change before");
    // The menu branch starts the next scene itself: StartNextScene takes (3, 5, 1) from slot 3 and clears it.
    g_bodyHooks[0x80071DCCu] = [root](CpuContext*) {
        Memory::Write32(root, 0x81230000u);
        for (uint32_t i = 0; i < 3; ++i) Memory::Write32(root + 0xC + 36 + i * 4, 0);
    };
    g_bodyHooks[0x8006D934u] = [root](CpuContext* router) {
        Memory::Write32(root + 0xC + 36, 3);
        Memory::Write32(root + 0xC + 40, 5);
        Memory::Write32(root + 0xC + 44, 1);
        CpuContext start = *router;
        start.gpr[4] = root;
        Call(0x80071DCCu, start);
    };
    Memory::Write32(root, 0);
    Call(0x8006D934u, cpu);
    Check(seen.size() == 3 && seen[2] == "change from 3:0 to 3:5:1", "scene.change: to is the scene the router started");
    // StartNextScene outside the router (OnSceneEnd's call) changes nothing.
    Memory::Write32(root, 0);
    CpuContext start = NewCpu();
    start.gpr[4] = root;
    Call(0x80071DCCu, start);
    Check(seen.size() == 3, "StartNextScene fires no point");
    g_log.clear();
    Check(Call(0x8007F4BCu, cpu), "frame: 8007F4BC registered");
    Call(0x8007F4BCu, cpu);
    Check(Joined() == "frame 1 | body 8007F4BC | frame 2 | body 8007F4BC", "frame fires before the game's code, counted");
    Check(points::scene::FrameCount() == 2, "frame: the count");
}

// ------------------------------------------------------------------------------------------------------------- card

void Card() {
    std::vector<std::string> order;
    std::vector<std::pair<uint32_t, bool>> starts;
    Boot([&](OwnerId owner) {
        points::card::taskStart.Subscribe(owner, [&](points::card::TaskStart& start) {
            starts.push_back({start.mode, start.followUp});
            order.push_back("start task " + Hex(start.task));
        });
        points::card::taskUpdate.Subscribe(owner, [&](points::card::TaskUpdate&) { order.push_back("before 1"); },
                                           [&](points::card::TaskUpdate&) { order.push_back("after 1"); }, 1);
        points::card::taskUpdate.Subscribe(owner, [&](points::card::TaskUpdate& update) {
            order.push_back("before 0 work " + Hex(update.work));
        }, [&](points::card::TaskUpdate&) { order.push_back("after 0"); }, 0);
        points::card::window.Subscribe(owner, [&](points::card::Window& w) { order.push_back("hide " + Hex(w.window)); },
                                       [&](points::card::Window&) { order.push_back("draw over"); });
    });
    const uint32_t kTask = 0x81230000u;
    g_bodyHooks[0x8007C488u] = [&](CpuContext* cpu) { cpu->gpr[3] = kTask; };
    g_bodyHooks[0x8007BB60u] = [&](CpuContext*) { order.push_back("flow"); };
    g_bodyHooks[0x801D5D10u] = [&](CpuContext*) { order.push_back("window"); };

    CpuContext cpu = NewCpu();
    cpu.gpr[3] = 2;
    Call(0x8007C488u, cpu);
    Check(starts.size() == 1 && starts[0].first == 2 && !starts[0].second, "card.task.start: mode 2, not a follow-up");
    Check(!order.empty() && order.back() == "start task " + Hex(kTask), "card.task.start: after Create, with its task");

    order.clear();
    cpu.gpr[3] = 0x81300000u;
    Call(0x8007BB60u, cpu);
    Check(order == std::vector<std::string>{"before 0 work 81300000", "before 1", "flow", "after 1", "after 0"},
          "card.task.update: before halves by priority, the flow once, after halves in reverse");

    order.clear();
    cpu.gpr[3] = 0x81400000u;
    Call(0x801D5D10u, cpu);
    Check(order == std::vector<std::string>{"hide 81400000", "window", "draw over"}, "card.window: around the draw");

    // card.follow_up: the boot load's finish state 8016E938 starts the task one frame after the first one is gone.
    const uint32_t kWork = 0x81500000u, kRecord = 0x81600000u;
    Memory::Write32(0x803F85F0u, kRecord);
    Memory::Write32(kRecord, 0x2218);
    Memory::Write32(kWork + 8, 0);
    Memory::Write32(kWork + 4, 7);
    Memory::Write32(kWork + 0xC, 0x8016E938u);
    points::card::FollowUp(3, "test");
    Check(points::card::FollowUpPending(), "card.follow_up: pending");
    g_log.clear();
    starts.clear();
    cpu.gpr[3] = kWork;
    Call(0x8016E938u, cpu);
    Check(Logged("body 8016E938") && !Logged("guest 8007C488(00000003)"), "card.follow_up: the first frame runs as usual");
    g_log.clear();
    Call(0x8016E938u, cpu);
    Check(Logged("guest 8007C488(00000003)") && !Logged("body 8016E938"),
          "card.follow_up: the second frame starts the task instead of the finish state");
    Check(starts.size() == 1 && starts[0].first == 3 && starts[0].second, "card.follow_up: card.task.start says follow-up");
    Check(Memory::Read32(kWork + 8) == kTask && Memory::Read32(kWork + 4) == 0 &&
          Memory::Read32(kWork + 0xC) == 0x8016E984u, "card.follow_up: the scene waits for the new task");
    Check(!points::card::FollowUpPending(), "card.follow_up: done");
    g_log.clear();
    Call(0x8016E938u, cpu);
    Check(Logged("body 8016E938"), "card.follow_up: nothing pending, the finish state runs");

    // An invalid record: no task, the finish state runs.
    Memory::Write32(kRecord, 0);
    Memory::Write32(kWork + 8, 0);
    points::card::FollowUp(3, "test");
    Call(0x8016E938u, cpu);
    g_log.clear();
    Call(0x8016E938u, cpu);
    Check(Logged("body 8016E938") && !Logged("guest 8007C488(00000003)"), "card.follow_up: no save on an invalid record");
    points::card::FollowUp(3, "test");
    points::card::CancelFollowUp();
    Check(!points::card::FollowUpPending(), "card.follow_up: cancelled");
}

// ------------------------------------------------------------------------------------------------------------- menu

void Menu() {
    std::vector<std::string> seen;
    Boot([&](OwnerId owner) {
        points::menu::topMode.Subscribe(owner, [](points::menu::TopMenuCreate&, uint32_t mode) { return mode == 6 ? 4u : mode; });
        points::menu::topAutoSave.Subscribe(owner, [](points::menu::TopMenu&, bool) { return true; });
        points::menu::topAutoSaveTest.Subscribe(owner, [&](points::menu::TopMenu&) { seen.push_back("test before"); },
                                                [&](points::menu::TopMenu&) { seen.push_back("test after"); });
        points::menu::texture.Provide(owner, points::menu::TextureKey(0xB, 0x100),
                                      [](points::menu::Texture&, const points::menu::TexturePoint::Vanilla&) { return 0x81700000u; });
        points::menu::texture.Provide(owner, points::menu::TextureKey(0xB, 0x101),
                                      [](points::menu::Texture& lookup, const points::menu::TexturePoint::Vanilla& vanilla) {
                                          return vanilla(lookup) + 1;
                                      });
        points::menu::pause.Subscribe(owner, [](points::menu::Pause&, points::menu::PauseList::Edit& edit) {
            if (edit.Items().size() < 8) edit.Add("test.item", 8);
        });
        points::menu::pauseInput.Subscribe(owner, [&](points::menu::PauseTask& task) { seen.push_back("input " + Hex(task.task)); });
        points::menu::pauseSelector.Subscribe(owner, [&](points::menu::PauseTask&) { seen.push_back("selector before"); },
                                              [&](points::menu::PauseTask&) { seen.push_back("selector after"); });
        points::menu::update.Subscribe(owner, [&](points::menu::Update& update) {
            seen.push_back("update " + std::to_string(static_cast<int>(update.screen)) + " " + Hex(update.work));
        });
    });
    g_bodyHooks[0x801CF608u] = [&](CpuContext* cpu) { seen.push_back("create mode " + std::to_string(cpu->gpr[4])); };
    g_bodyHooks[0x802CC200u] = [](CpuContext* cpu) { cpu->gpr[3] = 0x81800000u; };
    g_bodyHooks[0x801CE744u] = [&](CpuContext*) { seen.push_back("test"); };
    g_bodyHooks[0x801C19DCu] = [&](CpuContext*) { seen.push_back("menu cursor"); };
    g_bodyHooks[0x801C320Cu] = [&](CpuContext*) { seen.push_back("second list"); };
    g_bodyHooks[0x8015EA5Cu] = [&](CpuContext*) { seen.push_back("selector"); };

    CpuContext cpu = NewCpu();
    cpu.gpr[3] = 2;
    cpu.gpr[4] = 6;
    Call(0x801CF608u, cpu);
    Check(!seen.empty() && seen.back() == "create mode 4", "menu.top.mode: the filtered mode reaches KSTopMenu::Create");

    // menu.top.auto_save: only when the main menu opens after the credits.
    const uint32_t kTop = 0x80900000u;
    Memory::Write32(kTop + 0x50E8, 6);
    Memory::Write32(kTop + 0x10, 1);
    Memory::Write32(kTop + 0x5318, 0x801CE634u);
    cpu.gpr[3] = kTop;
    Call(0x801CEC28u, cpu);
    Check(Memory::Read32(kTop + 0x5318) == 0x801CE744u && (Memory::Read32(kTop + 0x1AB8) & 1) == 1,
          "menu.top.auto_save: true runs the game's auto-save test after the credits");
    Memory::Write32(kTop + 0x10, 0);
    Memory::Write32(kTop + 0x5318, 0x801CE634u);
    Memory::Write32(kTop + 0x1AB8, 0);
    Call(0x801CEC28u, cpu);
    Check(Memory::Read32(kTop + 0x5318) == 0x801CE634u && Memory::Read32(kTop + 0x1AB8) == 0,
          "menu.top.auto_save: not asked outside the way back from the credits");
    seen.clear();
    Call(0x801CE744u, cpu);
    Check(seen == std::vector<std::string>{"test before", "test", "test after"}, "menu.top.auto_save_test: around the test");

    // menu.texture
    cpu.gpr[3] = 0xB;
    cpu.gpr[4] = 0x100;
    g_log.clear();
    Call(0x802CC200u, cpu);
    Check(cpu.gpr[3] == 0x81700000u && !Logged("body 802CC200"), "menu.texture: a provided key answers without the lookup");
    cpu.gpr[3] = 0xB;
    cpu.gpr[4] = 0x101;
    Call(0x802CC200u, cpu);
    Check(cpu.gpr[3] == 0x81800001u, "menu.texture: vanilla() runs the lookup");
    cpu.gpr[3] = 0xB;
    cpu.gpr[4] = 0x200;
    g_log.clear();
    Call(0x802CC200u, cpu);
    Check(cpu.gpr[3] == 0x81800000u && Logged("body 802CC200"), "menu.texture: another key is the game's lookup");

    // menu.pause: three items; the test adds type 8, the adapter writes four and lays five rows out.
    const uint32_t kPause = 0x80A00000u, kR2 = 0x80400FC0u;
    Memory::Write16(kPause + 8, 3);
    for (uint32_t i = 0; i < 3; ++i) Memory::Write32(kPause + 0x310 + 4 * i, i);
    SetFloat(kR2 - 0x5278, 0.01f);
    SetFloat(0x80311874u, 0.07f);
    SetFloat(kR2 - 0x527C, 0.5f);
    SetFloat(kR2 - 0x5268, 0.3f);
    SetFloat(kR2 - 0x5264, 0.05f);
    cpu.gpr[3] = kPause;
    Call(0x8015F70Cu, cpu);
    Check(Memory::Read16(kPause + 8) == 4 && Memory::Read32(kPause + 0x310 + 12) == 8, "menu.pause: the added item");
    const float step = 0.01f + 0.07f, span = 0.5f * (step * 5.0f);
    Check(GetFloat(kPause + 0xC) == 0.3f && GetFloat(kPause + 0x10) == -span - 0.05f, "menu.pause: row 0 laid out, lifted");
    Check(GetFloat(kPause + 0xC + 8 * 5 + 4) == static_cast<float>(std::fma(static_cast<double>(step), 5.0, -static_cast<double>(span))),
          "menu.pause: row count + 1 laid out");
    Memory::Write16(kPause + 8, 8);
    for (uint32_t i = 0; i < 8; ++i) Memory::Write32(kPause + 0x310 + 4 * i, i);
    SetFloat(kPause + 0x10, 9.0f);
    Call(0x8015F70Cu, cpu);
    Check(Memory::Read16(kPause + 8) == 8 && GetFloat(kPause + 0x10) == 9.0f, "menu.pause: a full list is left alone");

    seen.clear();
    cpu.gpr[3] = 0x81B00000u;
    Call(0x8015FBA8u, cpu);
    Check(!seen.empty() && seen[0] == "input 81B00000", "menu.pause.input: before the update");
    seen.clear();
    Call(0x8015EA5Cu, cpu);
    Check(seen == std::vector<std::string>{"selector before", "selector", "selector after"}, "menu.pause.selector: around");

    // menu.update: after KSMenuCursor::HandleInput, before the other screens.
    seen.clear();
    cpu.gpr[3] = 0x81C00000u;
    Call(0x801C19DCu, cpu);
    Check(seen == std::vector<std::string>{"menu cursor", "update 0 81C00000"}, "menu.update: after HandleInput");
    seen.clear();
    Call(0x801C320Cu, cpu);
    Check(seen == std::vector<std::string>{"update 1 81C00000", "second list"}, "menu.update: before the second list");
    const uint32_t screens[] = {0x801B8FD4u, 0x801C9CCCu, 0x80180EC0u, 0x8016046Cu, 0x80176F10u, 0x8016F96Cu,
                                0x801DB1F8u, 0x801ED520u, 0x801EF530u, 0x801DD12Cu, 0x801DF088u, 0x801EB908u,
                                0x801DA1ECu, 0x801D62C0u};
    seen.clear();
    for (const uint32_t address : screens) Call(address, cpu);
    Check(seen.size() == std::size(screens), "menu.update: one event per screen function");
}

// ------------------------------------------------------------------------------- menu.top, menu.grand_battle (step 6)

constexpr uint32_t kNoDraw = 0x2000000u;

// The game's copy of the record: ids 0 .. count - 1 in order, the given states (+8), each label sprite's flags 9.
void FillSlots(uint32_t items, uint32_t labels, const std::vector<uint32_t>& states) {
    for (uint32_t k = 0; k < states.size(); ++k) {
        Memory::Write32(items + 0x2C * k, k);
        Memory::Write32(items + 0x2C * k + 8, states[k]);
        Memory::Write32(labels + 0xB4 * k, 9);
    }
}
std::vector<uint32_t> Words(uint32_t base, uint32_t stride, uint32_t count) {
    std::vector<uint32_t> words;
    for (uint32_t k = 0; k < count; ++k) words.push_back(Memory::Read32(base + stride * k));
    return words;
}
std::vector<bool> Hidden(uint32_t labels, uint32_t count) {
    std::vector<bool> hidden;
    for (uint32_t k = 0; k < count; ++k) hidden.push_back((Memory::Read32(labels + 0xB4 * k) & kNoDraw) != 0);
    return hidden;
}
void LoadLabels(uint32_t labels, uint32_t count) {
    for (uint32_t k = 0; k < count; ++k) {
        Memory::Write32(labels + 0xB4 * k + 8, 2);
        Memory::Write32(labels + 0xB4 * k + 0x24, 0x81F00000u + k);
    }
}

void MenuLists() {
    bool hideAll = false;
    Boot([&](OwnerId owner) {
        points::menu::top.Subscribe(owner, [&](points::menu::TopMenu&, points::menu::TopList::Edit& edit) {
            if (hideAll) {
                for (const char* id : {"top.grand_adventure", "top.grand_battle", "top.treasure", "top.card_collection",
                                       "top.options"}) {
                    edit.Remove(id);
                }
                return;
            }
            edit.Remove("top.card_collection");
        });
        points::menu::grandBattle.Subscribe(owner, [](points::menu::BattleMenu&, points::menu::GrandBattleList::Edit& edit) {
            edit.Remove("grand_battle.training");
        });
    });
    const uint32_t kTop = 0x80900000u, kItems = kTop + 0x4940, kLabels = kTop + 0x1C20;
    // The game's SetupMainMenuItems: the record's pairs into the items (Card Collection locked), the label models.
    g_bodyHooks[0x801CCD48u] = [&](CpuContext*) { FillSlots(kItems, kLabels, {1, 1, 1, 2, 1}); };
    CpuContext cpu = NewCpu();
    cpu.gpr[3] = kTop;
    g_log.clear();
    Call(0x801CCD48u, cpu);
    Check(Words(kItems, 0x2C, 5) == std::vector<uint32_t>{0, 1, 2, 4, 3}, "menu.top: Card Collection moves to the last slot");
    Check(Words(kItems + 8, 0x2C, 5) == std::vector<uint32_t>{1, 1, 1, 1, 0},
          "menu.top: shown entries keep their state, the hidden one gets 0");
    Check(Hidden(kLabels, 5) == std::vector<bool>{false, false, false, false, true}, "menu.top: the last label is not drawn");
    Check(!Logged("guest 801C3178(80904F68)"), "menu.top: no texture refresh before the pac is loaded");

    // RefreshAfterCardLoad with the scene up: the same arrangement again, no texture refresh.
    Memory::Write32(kTop + 4, 1);
    LoadLabels(kLabels, 5);
    g_log.clear();
    Call(0x801CCD48u, cpu);
    Check(Words(kItems, 0x2C, 5) == std::vector<uint32_t>{0, 1, 2, 4, 3} && !Logged("guest 801C3178(80904F68)"),
          "menu.top: the same slots after a card load, the labels kept");
    // A scene whose slots held the game's order: the labels follow the new ids.
    for (uint32_t k = 0; k < 5; ++k) Memory::Write32(kItems + 0x2C * k, k);
    g_log.clear();
    Call(0x801CCD48u, cpu);
    Check(Logged("guest 801C3178(80904F68)"), "menu.top: ListRefreshItemTextures when a loaded slot changed its id");

    // StateBuildMainMenu: the help line exists; the table's word 0 = id + 1 per slot, the shown line set again.
    for (uint32_t k = 0; k < 5; ++k) Memory::Write32(kTop + 0x4B98 + 0x14 * k, k + 1);
    Memory::Write32(kTop + 0x4B94, 3);
    Memory::Write32(kTop + 0x4EB8, 0x81E00000u);
    g_log.clear();
    Call(0x801D37B4u, cpu);
    Check(Words(kTop + 0x4B98, 0x14, 5) == std::vector<uint32_t>{1, 2, 3, 5, 4}, "menu.top: help table words id + 1");
    Check(Logged("guest 801C4C90(80904B94,00000003)"), "menu.top: HelpSetText of the shown entry");
    g_log.clear();
    Call(0x801D37B4u, cpu);
    Check(!Logged("guest 801C4C90(80904B94,00000003)"), "menu.top: the table is right, no second HelpSetText");
    Memory::Write32(kTop + 0x4EB8, 0);
    for (uint32_t k = 0; k < 5; ++k) Memory::Write32(kTop + 0x4B98 + 0x14 * k, k + 1);
    Call(0x801D37B4u, cpu);
    Check(Memory::Read32(kTop + 0x4B98 + 0x14 * 3) == 4, "menu.top: no help line yet, the table is left alone");

    // StateSlideInMainMenu: "cursor on Grand Battle" stays while slot 1 holds id 1.
    Memory::Write32(kTop + 0x20, 1);
    Call(0x801D38F8u, cpu);
    Check(Memory::Read32(kTop + 0x20) == 1, "menu.top: +0x20 kept, Grand Battle is in slot 1");
    Memory::Write32(kItems + 0x2C, 2);
    Call(0x801D38F8u, cpu);
    Check(Memory::Read32(kTop + 0x20) == 0, "menu.top: +0x20 cleared, slot 1 holds another entry");

    // A subscriber that hides every entry: the game's list stays.
    hideAll = true;
    Memory::Write32(kTop + 4, 0);
    Call(0x801CCD48u, cpu);
    Check(Words(kItems, 0x2C, 5) == std::vector<uint32_t>{0, 1, 2, 3, 4} &&
              Words(kItems + 8, 0x2C, 5) == std::vector<uint32_t>{1, 1, 1, 2, 1} &&
              Hidden(kLabels, 5) == std::vector<bool>(5, false),
          "menu.top: hiding every entry keeps the game's list");
    bool noted = false;
    for (const std::string& line : HookHub::Report()) noted = noted || line.find("every entry would be hidden") != std::string::npos;
    Check(noted, "menu.top: hiding every entry is reported");
    // Slots that are not each entry once (a save edited by hand): left alone.
    hideAll = false;
    g_bodyHooks[0x801CCD48u] = [&](CpuContext*) {
        FillSlots(kItems, kLabels, {1, 1, 1, 1, 1});
        Memory::Write32(kItems + 0x2C * 4, 7);
    };
    Call(0x801CCD48u, cpu);
    Check(Words(kItems, 0x2C, 5) == std::vector<uint32_t>{0, 1, 2, 3, 7}, "menu.top: a list with an unknown id is left alone");

    // KSBattleMenu::Init returns the task; work = task +0x14.
    const uint32_t kTask = 0x80B00000u, kWork = 0x80B10000u, kBItems = kWork + 0xEA4, kBLabels = kWork + 0x28FC;
    g_bodyHooks[0x801B04B4u] = [&](CpuContext* c) {
        Memory::Write32(kTask + 0x14, kWork);
        FillSlots(kBItems, kBLabels, {1, 1, 1, 1, 1, 2});
        c->gpr[3] = kTask;
    };
    cpu.gpr[3] = 0;
    Call(0x801B04B4u, cpu);
    Check(cpu.gpr[3] == kTask, "menu.grand_battle: Init still returns its task");
    Check(Words(kBItems, 0x2C, 6) == std::vector<uint32_t>{0, 1, 2, 4, 5, 3} &&
              Words(kBItems + 8, 0x2C, 6) == std::vector<uint32_t>{1, 1, 1, 1, 2, 0},
          "menu.grand_battle: Training last with state 0, Special Game keeps its lock");
    Check(Hidden(kBLabels, 6) == std::vector<bool>{false, false, false, false, false, true},
          "menu.grand_battle: the last label is not drawn");

    // Resume: SetupSprites resets the label flags; the hidden slot's flag comes back.
    g_bodyHooks[0x801B03BCu] = [&](CpuContext*) {
        for (uint32_t k = 0; k < 6; ++k) Memory::Write32(kBLabels + 0xB4 * k, 1);
    };
    cpu.gpr[3] = kTask;
    Call(0x801B03BCu, cpu);
    Check(Hidden(kBLabels, 6) == std::vector<bool>{false, false, false, false, false, true} &&
              Memory::Read32(kBLabels) == 1,
          "menu.grand_battle: Resume, the flag again on the hidden slot only");

    // ShowHelpText: entries 0-5 of the table get id + 1, the line set again.
    for (uint32_t k = 0; k < 14; ++k) Memory::Write32(kWork + 0x87C + 0x14 * k, k + 1);
    Memory::Write32(kWork + 0xB9C, 0x81D00000u);
    cpu.gpr[3] = kWork;
    g_log.clear();
    Call(0x801B171Cu, cpu);
    Check(Words(kWork + 0x87C, 0x14, 7) == std::vector<uint32_t>{1, 2, 3, 5, 6, 4, 7},
          "menu.grand_battle: help words id + 1 for the six rows, the special games untouched");
    Check(Logged("guest 8019A670(81D00000," + Hex(kWork + 0x87C) + ")"), "menu.grand_battle: ScrollTelop::SetText again");

    // RefreshGameStates: the same arrangement, no texture; from the game's order, the changed loaded labels.
    g_bodyHooks[0x801B0234u] = [&](CpuContext*) {
        for (uint32_t k = 0; k < 6; ++k) Memory::Write32(kBItems + 0x2C * k, k);
    };
    LoadLabels(kBLabels, 6);
    cpu.gpr[3] = kTask;
    g_log.clear();
    Call(0x801B0234u, cpu);
    Check(Words(kBItems, 0x2C, 6) == std::vector<uint32_t>{0, 1, 2, 4, 5, 3} &&
              !Logged("guest 801C515C(" + Hex(kBLabels + 0xB4 * 3) + ",00000002,0000005C,00000001)"),
          "menu.grand_battle: RefreshGameStates, the same slots, no texture");
    for (uint32_t k = 0; k < 6; ++k) Memory::Write32(kBItems + 0x2C * k, k);
    g_log.clear();
    Call(0x801B0234u, cpu);
    Check(Logged("guest 801C515C(" + Hex(kBLabels + 0xB4 * 3) + ",00000002,0000005C,00000001)") &&
              Logged("guest 801C515C(" + Hex(kBLabels + 0xB4 * 5) + ",00000002,0000005B,00000001)") &&
              !Logged("guest 801C515C(" + Hex(kBLabels) + ",00000002,00000058,00000001)"),
          "menu.grand_battle: label textures 0x58 + id on the slots whose id changed");
}

// ------------------------------------------------------------------------------------ select.stages (phase 5 step 8)

// The game's BuildStageList on a fresh record: places 0-9 and 12-21 from stage.select_order, RANDOM / VARIOUS at 10 / 11,
// the eight open stages value = id, state 1; the locked ones value -1, +4 the id, state 2.
void FillStagePage(uint32_t work, const std::vector<uint32_t>& order) {
    const uint32_t lockedMask = 0xBE666u;
    for (uint32_t cell = 0; cell < 22; ++cell) {
        const uint32_t item = work + 0x1864 + 0x2C * cell;
        Memory::Write32(work + 0x77C + 0xB4 * cell, 9);
        if (cell == 10 || cell == 11) {
            Memory::Write32(item, 0x14 + (cell - 10));
            Memory::Write32(item + 8, 1);
            continue;
        }
        const uint32_t id = order[cell < 10 ? cell : cell - 2];
        const bool locked = (lockedMask >> id & 1u) != 0;
        Memory::Write32(item, locked ? 0xFFFFFFFFu : id);
        Memory::Write32(item + 4, locked ? id : 0);
        Memory::Write32(item + 8, locked ? 2 : 1);
    }
}

void StageList() {
    const std::vector<uint32_t> order = {0, 1, 3, 2, 4, 5, 7, 6, 8, 9, 11, 10, 18, 19, 12, 13, 14, 15, 17, 16};
    // StagePage: a removed stage leaves its cell empty, the others fill the rest in the list's order.
    std::vector<uint32_t> shown(order.begin() + 1, order.end());
    std::swap(shown[3], shown[5]);  // arp_a (place 4) and lgt_b (place 6) after fsm_a's removal
    std::vector<std::string> notes;
    std::vector<uint32_t> withExtra = shown;
    withExtra.push_back(0x40);
    withExtra.push_back(1);
    const std::vector<int32_t> page = points::menu::StagePage(order, withExtra, &notes);
    const std::vector<int32_t> expected = {-1, 1, 3, 2, 7, 5, 4, 6, 8, 9, 0x14, 0x15, 11, 10, 18, 19, 12, 13, 14, 15, 17, 16};
    Check(page == expected, "select.stages: StagePage empties fsm_a's cell and swaps arp_a / lgt_b");
    Check(notes.size() == 1 && notes[0].find("64") != std::string::npos, "select.stages: an id off the page is noted, a repeat dropped");
    std::vector<uint32_t> all(order.begin(), order.end());
    std::vector<int32_t> vanilla(22);
    for (uint32_t c = 0; c < 22; ++c) vanilla[c] = c == 10 ? 0x14 : c == 11 ? 0x15 : static_cast<int32_t>(order[c < 10 ? c : c - 2]);
    Check(points::menu::StagePage(order, all) == vanilla, "select.stages: the whole list gives the game's page");
    Check(points::menu::StagePage(order, {}) ==
              std::vector<int32_t>{-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 0x14, 0x15, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1},
          "select.stages: an empty list leaves RANDOM and VARIOUS");

    // The adapter on 801C95CC: the script-like subscriber removes fsm_a and swaps arp_a with lgt_b.
    bool edit = true;
    Boot([&](OwnerId owner) {
        points::menu::stages.Subscribe(owner, [&](points::menu::StageSelect&, points::menu::StageList::Edit& e) {
            if (!edit) return;
            e.Remove("vanilla:fsm_a");
            e.Move("vanilla:lgt_b", mods::Anchor::Before("vanilla:arp_a"));
            e.Move("vanilla:arp_a", mods::Anchor::After("vanilla:arp_b"));
            e.Add("x:new", 0x40);
        });
    });
    for (uint32_t p = 0; p < 20; ++p) Memory::Write32(0x80318360u + 4 * p, order[p]);
    const uint32_t kWork = 0x80C00000u, kMenu = 0x80C10000u;
    g_bodyHooks[0x801C95CCu] = [&](CpuContext*) { FillStagePage(kWork, order); };
    Memory::Write32(kWork + 0x2308, kMenu);
    Memory::Write32(kMenu + 0xE4, 0);  // the last battle on fsm_a, fixed
    Memory::Write32(kMenu + 0xE8, 0);
    CpuContext cpu = NewCpu();
    cpu.gpr[3] = kWork;
    Call(0x801C95CCu, cpu);
    const auto item = [&](uint32_t cell, uint32_t o) { return Memory::Read32(kWork + 0x1864 + 0x2C * cell + o); };
    const auto drawn = [&](uint32_t cell) { return (Memory::Read32(kWork + 0x77C + 0xB4 * cell) & kNoDraw) == 0; };
    Check(item(0, 0) == 0xFFFFFFFFu && item(0, 4) == 0 && item(0, 8) == 4 && !drawn(0),
          "select.stages: fsm_a's cell is empty (value -1, state 4, icon not drawn)");
    Check(item(4, 0) == 7 && item(4, 8) == 1 && item(6, 0) == 4 && item(6, 8) == 1 && drawn(4) && drawn(6),
          "select.stages: arp_a and lgt_b swapped with their own words");
    Check(item(5, 0) == 0xFFFFFFFFu && item(5, 4) == 5 && item(5, 8) == 2 && item(1, 4) == 1 && item(1, 8) == 2,
          "select.stages: locked stages stay locked in place");
    Check(item(10, 0) == 0x14 && item(11, 0) == 0x15 && drawn(10) && drawn(11), "select.stages: RANDOM and VARIOUS at 10 / 11");
    Check(Memory::Read32(kMenu + 0xE8) == 2, "select.stages: the hidden fixed stage makes the cursor start on RANDOM");
    // No edit: the game's page stays, word for word.
    edit = false;
    Memory::Write32(kMenu + 0xE8, 0);
    Call(0x801C95CCu, cpu);
    bool same = true;
    for (uint32_t cell = 0; cell < 22; ++cell) same = same && drawn(cell) && item(cell, 8) != 4;
    Check(same && item(0, 0) == 0 && Memory::Read32(kMenu + 0xE8) == 0, "select.stages: a subscriber that edits nothing leaves the page");
}

// -------------------------------------------------------------------------------- select.characters (phase 6 step 6)

// The Versus grid (character.select_grid_versus): four columns of seven, the DATA cell 0x18-0x1B last in each.
const std::vector<uint32_t> kVersusGrid = {22, 17, 0, 2, 4, 23, 0x18, 7, 20, 1, 3, 5, 10, 0x19,
                                           14, 21, 11, 12, 19, 8, 0x1A, 16, 6, 9, 15, 13, 18, 0x1B};

// The game's BuildCellList on a record with Chaser (6) darkened and Eneru (0x10) a "?": value = id, state 1 for the
// open ones and the DATA cells.
void FillCharacterPage(uint32_t work) {
    Memory::Write32(work + 0x14, 1);
    Memory::Write32(work + 0x31F80, 28);
    Memory::Write32(work + 0x31F84, 7);
    for (uint32_t c = 0; c < 28; ++c) {
        const uint32_t id = kVersusGrid[c], item = work + 0x31F88 + 0x2C * c;
        Memory::Write32(work + 0x21CC + 0xB4 * c, 0x10821);
        Memory::Write32(item, id == 6 || id == 0x10 ? 0xFFFFFFFFu : id);
        Memory::Write32(item + 4, id == 0x10 ? 0xFFFFFFFFu : id);
        Memory::Write32(item + 8, id == 6 ? 2 : id == 0x10 ? 3 : 1);
    }
}

void CharacterList() {
    std::vector<uint32_t> order;
    for (const uint32_t id : kVersusGrid) if (id < 0x18) order.push_back(id);
    // CharacterPage: Shanks (7) leaves his cell empty, Luffy (0) and Zolo (1) change cells.
    std::vector<uint32_t> shown;
    for (const uint32_t id : order) if (id != 7) shown.push_back(id);
    std::iter_swap(std::find(shown.begin(), shown.end(), 0u), std::find(shown.begin(), shown.end(), 1u));
    std::vector<uint32_t> withExtra = shown;
    withExtra.push_back(0x20);
    withExtra.push_back(3);
    std::vector<std::string> notes;
    const std::vector<int32_t> page = points::menu::CharacterPage(order, withExtra, &notes);
    std::vector<int32_t> expected(order.begin(), order.end());
    expected[2] = 1;
    expected[6] = -1;
    expected[8] = 0;
    Check(page == expected, "select.characters: CharacterPage empties Shanks' cell and swaps Luffy / Zolo");
    Check(notes.size() == 1 && notes[0].find("32") != std::string::npos, "select.characters: an id off the page is noted, a repeat dropped");
    Check(points::menu::CharacterPage(order, order) == std::vector<int32_t>(order.begin(), order.end()),
          "select.characters: the whole list gives the game's page");

    // The adapter on 801BD518: the script-like subscriber of the fixture chara-select-list.
    static const char* const kCodes[24] = {"luf", "zor", "nam", "uso", "snj", "cho", "smk", "syn", "bon", "crc", "nic", "bgy",
                                           "kro", "krk", "mhk", "arn", "enl", "ace", "orm", "wpo", "bib", "tsg", "kui", "zef"};
    bool edit = true, removeAllOpen = false;
    Boot([&](OwnerId owner) {
        points::menu::characters.Subscribe(owner, [&](points::menu::CharSelect&, points::menu::CharacterList::Edit& e) {
            if (removeAllOpen) {
                for (const uint32_t id : order) {
                    if (id != 6 && id != 0x10) e.Remove(std::string("vanilla:") + kCodes[id]);
                }
                return;
            }
            if (!edit) return;
            e.Remove("vanilla:syn");
            e.Move("vanilla:zor", mods::Anchor::Before("vanilla:luf"));
            e.Move("vanilla:luf", mods::Anchor::After("vanilla:bib"));
            e.Add("x:new", 0x20);
        });
    });
    for (uint32_t c = 0; c < 28; ++c) Memory::Write32(0x80318108u + 4 * c, kVersusGrid[c]);
    const uint32_t kWork = 0x80C00000u, kMenu = 0x80C40000u;
    g_bodyHooks[0x801BD518u] = [&](CpuContext*) { FillCharacterPage(kWork); };
    Memory::Write32(kWork + 0x39F68, kMenu);
    Memory::Write32(kWork + 0x39F6C, kMenu);
    Memory::Write32(kWork + 0x39F70, kMenu + 0x7AC);
    Memory::Write32(kMenu + 4, 7);          // side 1's last fighter: Shanks, hidden
    Memory::Write32(kMenu + 0x7AC, 7);      // and its default
    Memory::Write32(kMenu + 0x68, 9);       // side 2: Crocodile, on the page
    Memory::Write32(kMenu + 0x7B8, 9);
    CpuContext cpu = NewCpu();
    cpu.gpr[3] = kWork;
    Call(0x801BD518u, cpu);
    const auto item = [&](uint32_t cell, uint32_t o) { return Memory::Read32(kWork + 0x31F88 + 0x2C * cell + o); };
    const auto drawn = [&](uint32_t cell) { return (Memory::Read32(kWork + 0x21CC + 0xB4 * cell) & kNoDraw) == 0; };
    Check(item(7, 0) == 0xFFFFFFFFu && item(7, 4) == 0xFFFFFFFFu && item(7, 8) == 4 && !drawn(7),
          "select.characters: Shanks' cell is empty (value -1, picture -1, state 4, face not drawn)");
    Check(item(2, 0) == 1 && item(2, 8) == 1 && item(9, 0) == 0 && item(9, 4) == 0 && drawn(2) && drawn(9),
          "select.characters: Luffy and Zolo swapped with their own words");
    Check(item(22, 0) == 0xFFFFFFFFu && item(22, 4) == 6 && item(22, 8) == 2 && item(18, 8) == 1 && item(23, 4) == 9 && item(21, 8) == 3,
          "select.characters: a darkened fighter keeps its cell and words");
    Check(item(6, 0) == 0x18 && item(13, 0) == 0x19 && item(27, 0) == 0x1B && drawn(6), "select.characters: the DATA row stays");
    Check(Memory::Read32(kMenu + 0x7AC) == 22 && Memory::Read32(kMenu + 0x7B8) == 9,
          "select.characters: side 1's start fighter left the page, its default is the first open fighter (Kuina); side 2 keeps Crocodile");

    // Restart: SetupSprites rewrote the face flags; StatePlaceCells' adapter flags the empty cell again.
    g_bodyHooks[0x801BF874u] = [&](CpuContext*) { Memory::Write32(kWork + 0x21CC + 0xB4 * 7, 0x10821); };
    Call(0x801BF874u, cpu);
    Check(!drawn(7) && drawn(2), "select.characters: after StatePlaceCells the empty cell is not drawn again");

    // Y: the seed skips each draw whose first open id is Shanks. The body draws as UpdateRandomPick does.
    const uint32_t kCursor = 0x80C50000u;
    Memory::Write32(kCursor + 0xFC, kWork);
    Memory::Write32(0x803FC880u, 0x41F00000u);  // 30.0f
    const auto next = [](uint32_t s) { return s * 0x41C64E6Du + 0x3039u; };
    const auto firstOpen = [&](uint32_t s) {
        for (;;) {
            s = next(s);
            const uint32_t id = ((s >> 16) & 0x7FFFu) % 24;
            if (id != 6 && id != 0x10) return id;
        }
    };
    uint32_t seed = 1;
    while (firstOpen(seed) != 7) seed = next(seed);
    uint32_t drawnId = 99;
    g_bodyHooks[0x801B7850u] = [&](CpuContext*) { drawnId = firstOpen(Memory::Read32(0x803F8488u)); };
    Memory::Write32(0x803F8488u, seed);
    Memory::Write32(kCursor + 0x40, 4);  // the fifth frame: a draw
    cpu.gpr[3] = kCursor;
    Call(0x801B7850u, cpu);
    Check(drawnId != 7 && drawnId < 24 && Memory::Read32(0x803F8488u) != seed, "select.characters: the random pick never draws the hidden Shanks");
    Memory::Write32(0x803F8488u, seed);
    Memory::Write32(kCursor + 0x40, 5);  // the sixth frame: no draw, the seed is left
    Call(0x801B7850u, cpu);
    Check(drawnId == 7 && Memory::Read32(0x803F8488u) == seed, "select.characters: a frame without a draw keeps the seed");
    // P187: a draw whose first open id is already shown keeps the seed and the game's pick.
    uint32_t shownSeed = 1;
    while (firstOpen(shownSeed) == 7) shownSeed = next(shownSeed);
    Memory::Write32(0x803F8488u, shownSeed);
    Memory::Write32(kCursor + 0x40, 9);  // the tenth frame: a draw
    Call(0x801B7850u, cpu);
    Check(drawnId == firstOpen(shownSeed) && Memory::Read32(0x803F8488u) == shownSeed,
          "select.characters: a draw whose first pick is shown keeps the seed and the pick");

    // The Tournament roll (801BE6BC): an entrant the body committed as the hidden Shanks is drawn again among the fighters
    // shown, with costume 0; the others keep their words. The body commits three entrants as CommitEntrant does.
    Memory::Write32(kMenu + 0x7F4, 2);
    Memory::Write32(kWork + 0xE8, 1);
    g_bodyHooks[0x801BE6BCu] = [&](CpuContext*) {
        const uint32_t ids[3] = {9, 7, 0};
        for (uint32_t k = 0; k < 3; ++k) {
            const uint32_t n = 1 + k, entrant = kMenu + 0x108 + 0x64 * n;
            Memory::Write32(entrant, ids[k]);
            Memory::Write32(entrant + 4, 1);
            Memory::Write32(entrant + 8, 0x12);
            Memory::Write32(kWork + (n + 0xD) * 0xB4 + 0x238, ids[k] + 0xBD);
        }
        Memory::Write32(kMenu + 4, 0);
        Memory::Write32(kWork + 0xE8, 4);
    };
    Memory::Write32(0x803F8488u, seed);
    cpu.gpr[3] = kWork;
    Call(0x801BE6BCu, cpu);
    const uint32_t redrawn = Memory::Read32(kMenu + 0x108 + 0x64 * 2);
    Check(redrawn != 7 && redrawn < 24 && redrawn != 6 && redrawn != 0x10 && Memory::Read32(kMenu + 0x108 + 0x64 * 2 + 4) == 0 &&
              Memory::Read32(kMenu + 0x108 + 0x64 * 2 + 8) == 0x12 && Memory::Read32(kWork + (2 + 0xD) * 0xB4 + 0x238) == redrawn + 0xBD,
          "select.characters: the Tournament roll draws the hidden Shanks again (a shown open fighter, costume 0, its face)");
    Check(Memory::Read32(kMenu + 0x108 + 0x64) == 9 && Memory::Read32(kMenu + 0x108 + 0x64 * 3) == 0 &&
              Memory::Read32(kMenu + 0x108 + 0x64 + 4) == 1 && Memory::Read32(0x803F8488u) != seed,
          "select.characters: the roll's other entrants keep their words");
    Memory::Write32(kMenu + 0x7F4, 0);
    cpu.gpr[3] = kCursor;

    // No edit: the game's page stays, word for word; no open fighter left: the game's page is kept.
    edit = false;
    cpu.gpr[3] = kWork;
    Call(0x801BD518u, cpu);
    bool same = true;
    for (uint32_t c = 0; c < 28; ++c) same = same && drawn(c) && item(c, 8) != 4;
    Check(same && item(2, 0) == 0 && item(7, 0) == 7, "select.characters: a subscriber that edits nothing leaves the page");
    // P187: with nothing hidden a draw frame keeps the seed and the game's pick (Shanks).
    Memory::Write32(0x803F8488u, seed);
    Memory::Write32(kCursor + 0x40, 4);
    cpu.gpr[3] = kCursor;
    Call(0x801B7850u, cpu);
    Check(drawnId == 7 && Memory::Read32(0x803F8488u) == seed, "select.characters: a draw frame with nothing hidden keeps the seed and the pick");
    cpu.gpr[3] = kWork;
    removeAllOpen = true;
    Call(0x801BD518u, cpu);
    same = true;
    for (uint32_t c = 0; c < 28; ++c) same = same && drawn(c) && item(c, 8) != 4;
    Check(same, "select.characters: a page without an open fighter is refused (the game's page stays)");
}

// -------------------------------------------------------------------------------------------------------- adventure

void Adventure() {
    std::vector<std::string> seen;
    bool hold = false, replace = false, skip = false;
    Boot([&](OwnerId owner) {
        points::adventure::mapIdle.Subscribe(owner, [&](points::adventure::MapIdle& idle) {
            seen.push_back("idle " + std::to_string(static_cast<int>(idle.reason)));
            if (hold) idle.Hold();
        });
        points::menu::update.Subscribe(owner, [&](points::menu::Update& update) {
            seen.push_back("update " + std::to_string(static_cast<int>(update.screen)));
            if (replace && update.screen == points::menu::Screen::SeaMap) update.ReplaceFrame();
        });
        points::adventure::mapAreaEntered.Subscribe(owner, [&](points::adventure::Map&) { seen.push_back("area"); });
        points::adventure::mapExit.Subscribe(owner, [&](points::adventure::Map&) { seen.push_back("exit"); });
        points::adventure::creditsScroll.Subscribe(owner, [&](points::adventure::CreditsScroll& scroll) {
            seen.push_back("scroll " + std::to_string(scroll.frame));
            if (skip) scroll.Skip();
        });
        points::adventure::creditsScrollEnd.Subscribe(owner, [&](points::adventure::Credits&) { seen.push_back("scroll end"); });
        points::adventure::creditsEnd.Subscribe(owner, [&](points::adventure::Credits&) { seen.push_back("credits end"); });
    });
    g_bodyHooks[0x801A4AE4u] = [&](CpuContext*) { seen.push_back("free sail"); };
    const uint32_t kMap = 0x81D00000u;
    CpuContext cpu = NewCpu();
    cpu.gpr[3] = kMap;

    Call(0x801A4AE4u, cpu);
    Check(seen == std::vector<std::string>{"idle 0", "update 6", "free sail"}, "adventure.map.idle, then menu.update, then the map");
    seen.clear();
    Call(0x801A68F0u, cpu);  // back from a battle
    Call(0x801A2240u, cpu);  // an area load in the same frame keeps the battle
    Call(0x801A4AE4u, cpu);
    Call(0x801A4AE4u, cpu);
    Check(seen == std::vector<std::string>{"area", "idle 1", "update 6", "free sail", "idle 0", "update 6", "free sail"},
          "adventure.map.idle: reason battle once, then none");
    seen.clear();
    Call(0x801A2240u, cpu);
    Call(0x801A4AE4u, cpu);
    Check(!seen.empty() && seen[1] == "idle 2", "adventure.map.idle: reason area");
    Call(0x801A68F0u, cpu);
    seen.clear();
    Call(0x8019D378u, cpu);
    Call(0x801A4AE4u, cpu);
    Check(seen.size() >= 2 && seen[0] == "exit" && seen[1] == "idle 0", "adventure.map.exit clears the reason");
    hold = true;
    seen.clear();
    Call(0x801A4AE4u, cpu);
    Check(seen == std::vector<std::string>{"idle 0"}, "adventure.map.idle: Hold() skips menu.update and the map");
    hold = false;
    replace = true;
    seen.clear();
    Call(0x801A4AE4u, cpu);
    Check(seen == std::vector<std::string>{"idle 0", "update 6"}, "menu.update: ReplaceFrame() skips the sea map's idle state");
    replace = false;

    // credits
    const uint32_t kTop = 0x80E00000u;
    cpu.gpr[3] = kTop;
    Memory::Write32(kTop + 0x5318, 0x801CE2D4u);
    g_bodyHooks[0x801CE634u] = [](CpuContext* c) { Memory::Write32(c->gpr[3] + 0x5318, 0x801CE744u); };
    seen.clear();
    Call(0x801CE634u, cpu);
    Check(seen.empty(), "adventure.credits.end: not without a staff roll");
    g_bodyHooks[0x801CE2D4u] = [](CpuContext* c) {
        const uint32_t frame = Memory::Read32(c->gpr[3] + 0x30);
        if (frame >= 0x2A30u) Memory::Write32(c->gpr[3] + 0x5318, 0x801CE204u);
        Memory::Write32(c->gpr[3] + 0x30, frame + 1);
    };
    Memory::Write32(kTop + 0x30, 0);
    seen.clear();
    Call(0x801CE2D4u, cpu);
    skip = true;
    Call(0x801CE2D4u, cpu);
    skip = false;
    Check(seen == std::vector<std::string>{"scroll 0", "scroll 1", "scroll end"},
          "adventure.credits.scroll: Skip() makes the step the last; scroll_end after it");
    Check(Memory::Read32(kTop + 0x30) == 0x2A31u, "adventure.credits.skip: the frame was the last one");
    seen.clear();
    Call(0x801CE634u, cpu);
    Check(seen == std::vector<std::string>{"credits end"}, "adventure.credits.end: after a staff roll");
    seen.clear();
    Memory::Write32(kTop + 0x5318, 0x801CE634u);
    Call(0x801CE634u, cpu);
    Check(seen.empty(), "adventure.credits.end: once");
}

// ----------------------------------------------------------------------------------------------- battle, fighter

// Phase 9 step 1: fighter.param_reset after CharaParam::Create 800936B4 (cp = its result, player = r4, the fighter from
// the table 0x803F7E18) and CharaParam::Reset 8009333C (player = cp +0x132); not fired for a Create that returned 0.
void FighterParam() {
    std::vector<std::string> seen;
    Boot([&](OwnerId owner) {
        points::fighter::paramReset.Subscribe(owner, [&](points::fighter::ParamReset& r) {
            seen.push_back(std::string(r.create ? "create " : "reset ") + Hex(r.cp) + " " + Hex(r.fighter) + " " +
                           std::to_string(r.player));
        });
    });
    Memory::Write32(0x803F7E18u + 4, 0x81100000u);  // player 2's Chara
    uint32_t made = 0x81200000u;
    g_bodyHooks[0x800936B4u] = [&](CpuContext* cpu) {
        seen.push_back("create body");
        cpu->gpr[3] = made;
    };
    g_bodyHooks[0x8009333Cu] = [&](CpuContext*) { seen.push_back("reset body"); };
    CpuContext cpu = NewCpu();
    cpu.gpr[3] = 0x81300000u;  // chara data
    cpu.gpr[4] = 1;
    Call(0x800936B4u, cpu);
    Memory::Write16(made + 0x132, 1);
    cpu.gpr[3] = made;
    Call(0x8009333Cu, cpu);
    made = 0;
    cpu.gpr[3] = 0x81300000u;
    Call(0x800936B4u, cpu);
    Check(seen == std::vector<std::string>{"create body", "create 81200000 81100000 1", "reset body",
                                           "reset 81200000 81100000 1", "create body"},
          "fighter.param_reset: after Create (its result) and Reset, not for a failed Create");
}

void Battle() {
    std::vector<std::string> seen;
    Boot([&](OwnerId owner) {
        points::battle::tick.Subscribe(owner, [&](points::battle::Tick& tick) { seen.push_back("tick " + Hex(tick.battle)); });
        points::battle::damage.Subscribe(owner, [](points::battle::Damage& damage) {
            if (damage.amount < 0) damage.amount = 0;
        }, nullptr);
        points::battle::hitResult.Subscribe(owner, [&](points::battle::HitResult& hit) { seen.push_back("hit before " + Hex(hit.info)); },
                                            [&](points::battle::HitResult&) { seen.push_back("hit after"); });
        points::battle::clock.Subscribe(owner, [&](points::battle::Clock&) { seen.push_back("clock before"); },
                                        [&](points::battle::Clock&) { seen.push_back("clock after"); });
        points::fighter::hitReaction.Subscribe(owner, [&](points::fighter::HitReaction& hit) {
            seen.push_back("reaction before " + Hex(hit.fighter));
        }, [&](points::fighter::HitReaction&) { seen.push_back("reaction after"); });
    });
    g_bodyHooks[0x80092F88u] = [&](CpuContext* cpu) { seen.push_back("hp " + std::to_string(static_cast<int32_t>(cpu->gpr[4]))); };
    g_bodyHooks[0x800A2EBCu] = [&](CpuContext*) { seen.push_back("round"); };
    g_bodyHooks[0x800543A0u] = [&](CpuContext*) { seen.push_back("resolve"); };
    g_bodyHooks[0x800A2C38u] = [&](CpuContext*) { seen.push_back("timer"); };
    g_bodyHooks[0x8003EA30u] = [&](CpuContext*) { seen.push_back("damage main"); };
    CpuContext cpu = NewCpu();
    cpu.gpr[3] = 0x82000000u;
    cpu.gpr[4] = 0xFFFFFFF6u;  // -10
    Call(0x80092F88u, cpu);
    cpu.gpr[4] = 25;
    Call(0x80092F88u, cpu);
    Check(seen == std::vector<std::string>{"hp 0", "hp 25"}, "battle.damage: the before half's amount reaches ChangeHp");
    seen.clear();
    Call(0x800A2EBCu, cpu);
    Check(seen == std::vector<std::string>{"tick 82000000", "round"}, "battle.tick: before the round task's tick");
    seen.clear();
    cpu.gpr[4] = 0x82100000u;
    Call(0x800543A0u, cpu);
    Call(0x800A2C38u, cpu);
    Call(0x8003EA30u, cpu);
    Check(seen == std::vector<std::string>{"hit before 82100000", "resolve", "hit after", "clock before", "timer",
                                           "clock after", "reaction before 82000000", "damage main", "reaction after"},
          "battle.hit_result, battle.clock, fighter.hit_reaction: phased around the base");
}

// ------------------------------------------------------------------------------------------------------ gfx, input

void GfxAndInput() {
    bool allow = false;
    int reads = 0;
    Boot([&](OwnerId owner) {
        points::gfx::outline.Subscribe(owner, [&](points::gfx::Outline& outline) { return allow || outline.r != 40; });
        points::input::padRead.Subscribe(owner, [&](points::input::PadRead&) { ++reads; });
    });
    CpuContext cpu = NewCpu();
    cpu.gpr[3] = 40;
    g_log.clear();
    Call(0x802E13F8u, cpu);
    Check(!Logged("body 802E13F8"), "gfx.outline: denied, the pass is skipped");
    allow = true;
    Call(0x802E13F8u, cpu);
    Check(Logged("body 802E13F8"), "gfx.outline: allowed, the game's pass runs");
    g_log.clear();
    points::gfx::SetClearColor(cpu, 0x11223344u);
    const uint32_t color = points::detail::ScratchBelow(cpu, 4);
    Check(Logged("guest 8025A0E8(" + Hex(color) + ")") && Memory::Read32(color) == 0x11223344u,
          "gfx.clear_color: VideoSys::SetClearColor with the colour below the caller's stack");
    points::input::FirePadRead();
    points::input::FirePadRead();
    Check(reads == 2, "input.pad_read: once per FirePadRead");
}

// ------------------------------------------------------------------------------------------- bundled model-outline

void ModelOutlineMod() {
    Check(mods::bundled::Find("model-outline") != nullptr, "model-outline is a bundled mod");
    ModelOutline::SetEnabled(false);  // [video] model_outline = false, without reading Config.toml
    Boot(nullptr, {});
    Check(mods::bundled::Enabled("model-outline"), "model-outline: on by default");
    CpuContext cpu = NewCpu();
    g_log.clear();
    Call(0x802E13F8u, cpu);
    Check(!Logged("body 802E13F8"), "model-outline on, outline off: the game's pass is skipped");
    ModelOutline::SetEnabled(true);
    Call(0x802E13F8u, cpu);
    Check(Logged("body 802E13F8"), "model-outline on, outline on: the game's pass runs");

    ModelOutline::SetEnabled(false);
    Boot(nullptr, {"model-outline"});  // --disable-mod model-outline
    Check(!mods::bundled::Enabled("model-outline"), "--disable-mod model-outline: off");
    Check(!points::gfx::outline.HasSubscribers(), "--disable-mod model-outline: gfx.outline has no subscriber");
    g_log.clear();
    Check(Call(0x802E13F8u, cpu), "--disable-mod model-outline: 802E13F8 still has its entry");
    Check(Logged("body 802E13F8"), "--disable-mod model-outline: the site runs the game's code, whatever the setting");
}

// Phase 5 step 2 (mods/points/stage.h H6): the base-keyed switches on a router that makes 0x40 "t:docks" an extended
// stage of base 0xA ("vanilla:arb_a").
void StageSwitches() {
    const auto router = [](uint32_t id, const std::function<bool(const std::string&)>& provided) {
        points::stage::Route route;
        if (id == 0x40) {
            route.stringId = "t:docks";
            route.baseId = 0xA;
            route.key = provided("t:docks") ? "t:docks" : provided("vanilla:arb_a") ? "vanilla:arb_a" : "";
        } else if (id == 0xA || id == 0xB) {
            route.stringId = id == 0xA ? "vanilla:arb_a" : "vanilla:arb_b";
            route.key = provided(route.stringId) ? route.stringId : "";
        }
        return route;
    };
    constexpr uint32_t kParam = 0x80100000u, kStageMan = 0x80110000u, kOut = 0x80120000u;
    const auto setup = [&](uint32_t id) {
        Memory::Write32(0x803F85A0u, kParam);
        Memory::Write32(kParam + 0x10, id);
        Memory::Write32(0x803F85B0u, kStageMan);
        Memory::Write32(kStageMan + 4, id);
        // The bodies: arb_a's light colour 0x11223344 and damage-ignore 1; every other id white and 0.
        g_bodyHooks[0x8004BEA8u] = [](CpuContext* cpu) {
            Memory::Write32(cpu->gpr[3], Memory::Read32(Memory::Read32(0x803F85A0u) + 0x10) == 0xA ? 0x11223344u : 0xFFFFFFFFu);
        };
        g_bodyHooks[0x800F8280u] = [](CpuContext* cpu) { cpu->gpr[3] = Memory::Read32(Memory::Read32(0x803F85B0u) + 4) == 0xA ? 1 : 0; };
    };
    const auto light = [&](uint32_t id) {
        setup(id);
        CpuContext cpu = NewCpu();
        cpu.gpr[3] = kOut;
        Call(0x8004BEA8u, cpu);
        return Memory::Read32(kOut);
    };
    const auto damage = [&](uint32_t id) {
        setup(id);
        CpuContext cpu = NewCpu();
        cpu.gpr[3] = 0x80130000u;
        cpu.gpr[5] = 0x80140000u;
        Call(0x800F8280u, cpu);
        return cpu.gpr[3];
    };

    Boot(nullptr);
    points::stage::SetRouter(router);
    Check(light(0xB) == 0xFFFFFFFFu && Memory::Read32(kParam + 0x10) == 0xB, "stage switches: a vanilla stage runs its body");
    Check(light(0x40) == 0x11223344u && Memory::Read32(kParam + 0x10) == 0x40,
          "stage switches: an extended stage gets its base's light colour, the id word restored");
    Check(damage(0x40) == 1 && Memory::Read32(kStageMan + 4) == 0x40 && damage(0xB) == 0,
          "stage switches: an extended stage gets its base's damage-ignore case (StageMan +4 restored)");
    points::stage::SetRouter({});
    Check(light(0x40) == 0xFFFFFFFFu, "stage switches: without a router every call is the base body as it is");

    // A provider of the base stage reaches its extended stages; the extended stage's own provider wins.
    Boot([](OwnerId owner) {
        points::stage::light_color.Provide(owner, "vanilla:arb_a",
                                           [](points::stage::LightColor& ctx, const auto& vanilla) { return vanilla(ctx) ^ 0xFFu; });
        points::stage::damage_ignore.Provide(owner, "t:docks", [](points::stage::DamageIgnore& ctx, const auto&) {
            return ctx.stage == 0x40 && ctx.base == 0xA && ctx.stageId == "t:docks" && ctx.hit == 0x80140000u ? false : true;
        });
    });
    points::stage::SetRouter(router);
    Check(light(0x40) == 0x112233BBu && light(0xA) == 0x112233BBu && light(0xB) == 0xFFFFFFFFu,
          "stage switches: the base's provider answers for the base and its extended stage");
    Check(damage(0x40) == 0 && damage(0xA) == 1, "stage switches: the extended stage's own provider answers (its context)");
    Check(points::stage::ProvidersOf("t:docks") == "stage.damage_ignore (test)" &&
              points::stage::ProvidersOf("vanilla:arb_a") == "stage.light_color (test)",
          "stage switches: ProvidersOf names the point and owner");
    points::stage::SetRouter({});
}

// Phase 5 step 10 (docs/mod-system-phase5.md H12, H13): stage.random_pool on PickStage 80071848, the round draw's flag on
// Battle::PickNextStage 800524B0 and training.stage after KSBattleMenu::ApplyExitSettings 801ADA80.
void StagePool() {
    constexpr uint32_t kRoot = 0x80200000u, kEntry = kRoot + 0x70, kBlock = 0x80210000u, kTask = 0x80220000u;
    constexpr uint32_t kBattle = 0x80230000u;
    const std::vector<points::stage::CatalogStage> catalog = {
        {0x0, "vanilla:fsm_a", true, true, true}, {0x1, "vanilla:fsm_b", true, true, true}, {0xC, "vanilla:mrj_a", true, true, true},
        {0x40, "t:docks", false, false, true}, {0x41, "t:drum", false, true, true}};
    const auto pick = [&](uint32_t mode) {
        Memory::Write32(kEntry + 0x7D0, mode);
        Memory::Write32(kEntry + 0x7CC, 0x7);
        g_bodyHooks[0x80071848u] = [](CpuContext* cpu) { cpu->gpr[3] = 0x77; };
        CpuContext cpu = NewCpu();
        cpu.gpr[3] = kRoot;
        cpu.gpr[4] = kEntry;
        Call(0x80071848u, cpu);
        return cpu.gpr[3];
    };
    const auto bodyRan = [] { return std::find(g_log.begin(), g_log.end(), "body 80071848") != g_log.end(); };

    // No subscriber and no visible added stage: the game's draw.
    Boot(nullptr);
    points::stage::SetCatalog([&] {
        auto c = catalog;
        c[4].visible = false;
        return c;
    });
    Check(pick(2) == 0x77 && bodyRan(), "random_pool: without a subscriber or a visible added stage PickStage runs as it is");
    // A visible added stage joins the pool: rand 0 << 3 takes n 0 of fsm_a, fsm_b, mrj_a (open: GetStageState 0) and t:drum.
    points::stage::SetCatalog([&] { return catalog; });
    g_log.clear();
    g_guestResults[0x800758FCu] = 0;
    g_guestResults[0x80226D54u] = 3u << 3;
    Memory::Write32(kRoot + 0x1998, 0);
    Check(pick(3) == 0x41 && !bodyRan() && Memory::Read32(kRoot + 0x1998) == 0x1003u,
          "random_pool: a visible open added stage is drawn after the vanilla bits (n 3 of 4), the bag word refilled less none");
    Check(pick(0) == 0x77, "random_pool: mode 0 (fixed) runs the game's code");
    g_guestResults[0x800758FCu] = 2;  // everything locked: an empty pool
    g_log.clear();
    Check(pick(2) == 0x77 && bodyRan(), "random_pool: an empty pool runs the game's own draw");

    // A subscriber removes every vanilla stage and adds the hidden t:docks.
    Boot([](OwnerId owner) {
        points::stage::random_pool.Subscribe(owner, [](points::stage::Pool& ctx, points::stage::PoolList::Edit& edit) {
            std::vector<std::string> ids;
            for (const auto& item : edit.Items()) ids.push_back(item.id);
            for (const std::string& id : ids) {
                if (id.rfind("vanilla:", 0) == 0) edit.Remove(id);
            }
            edit.Add("t:docks", 0xFFFFFFFFu);
            edit.Add("vanilla:db0", 0xFFFFFFFFu);  // no stage a draw can take: dropped with a note
            Check(ctx.mode == 2 && ctx.root == kRoot, "random_pool: the context has the mode and the root");
        });
    });
    points::stage::SetCatalog([&] { return catalog; });
    g_guestResults[0x800758FCu] = 0;
    g_guestResults[0x80226D54u] = 0;
    Memory::Write32(kRoot + 0x1990, 0xFFFFFu);
    bool onlyAdded = true;
    for (int i = 0; i < 4; ++i) {
        const uint32_t stage = pick(2);
        onlyAdded = onlyAdded && (stage == 0x40 || stage == 0x41);
    }
    Check(onlyAdded && Memory::Read32(kRoot + 0x1990) == 0, "random_pool: a pool of added stages only draws them; the game's word is ANDed to 0");
    const auto report = HookHub::Report();
    Check(std::any_of(report.begin(), report.end(), [](const std::string& l) { return l.find("'vanilla:db0' is no stage a draw can take") != std::string::npos; }),
          "random_pool: an id no draw can take is dropped with a note");

    // stage.round_drawn: flag 0x800 for an extended id; a vanilla id and "none" (0x14) are the game's.
    const auto roundDraw = [&](uint32_t drawn) {
        Memory::Write32(0x803F8590u, kBattle);
        Memory::Write32(kBattle, 0x1);
        g_bodyHooks[0x800524B0u] = [drawn](CpuContext*) { Memory::Write32(kBattle + 0x7AC, drawn); };
        CpuContext cpu = NewCpu();
        Call(0x800524B0u, cpu);
        return Memory::Read32(kBattle);
    };
    Check(roundDraw(0x41) == 0x801u && roundDraw(0x14) == 0x1u && roundDraw(0x5) == 0x1u,
          "round_drawn: flag 0x800 is set for an extended id only (the game sets it for 0-0x13)");

    // training.stage: after the base the answer goes into the block and both root copies.
    const auto exitSettings = [&](uint32_t request) {
        g_bodyHooks[0x801ADA80u] = [request](CpuContext* cpu) {
            const uint32_t block = cpu->gpr[3];
            Memory::Write32(block, request);
            Memory::Write32(block + 0xE4, request == 10 ? 0xC : 0x3);
            for (const uint32_t at : {0x8BCu, 0x9C0u}) {
                Memory::Write32(kRoot + at, request);
                Memory::Write32(kRoot + at + 0xE4, Memory::Read32(block + 0xE4));
            }
        };
        g_guestResults[0x802587C8u] = kTask;
        Memory::Write32(kTask + 0x14, kRoot);
        CpuContext cpu = NewCpu();
        cpu.gpr[3] = kBlock;
        Call(0x801ADA80u, cpu);
        return Memory::Read32(kBlock + 0xE4);
    };
    uint32_t answer = 0x40;
    Boot([&answer](OwnerId owner) {
        points::stage::training_stage.Subscribe(owner, [&answer](points::stage::Training& ctx, uint32_t stage) {
            return ctx.vanilla == 0xC && stage == 0xC ? answer : stage;
        });
    });
    points::stage::SetCatalog([&] { return catalog; });
    Check(exitSettings(10) == 0x40 && Memory::Read32(kRoot + 0x8BC + 0xE4) == 0x40 && Memory::Read32(kRoot + 0x9C0 + 0xE4) == 0x40,
          "training.stage: the answer is in the block and both root copies");
    Check(exitSettings(6) == 0x3 && Memory::Read32(kRoot + 0x8BC + 0xE4) == 0x3, "training.stage: another request is left alone");
    answer = 0x30;
    Check(exitSettings(10) == 0xC && points::stage::TrainingStage(0xC) == 0xC, "training.stage: an id with no hook record keeps 0xC");
    answer = 0x41;
    Check(points::stage::TrainingStage(0xC) == 0x41, "training.stage: TrainingStage (the test entry) runs the filter");
    Boot(nullptr);
    Check(exitSettings(10) == 0xC && points::stage::TrainingStage(0xC) == 0xC, "training.stage: no subscriber, stage 0xC");
    points::stage::SetCatalog({});
}

}  // namespace

// Phase 6 step 10 (docs/mod-system-phase6.md I8, I11): ai.tick after UpdateAiMan 80020564, ai.select_mode at CpuAI::Update
// 800177A0, ai.choose_command on SelectAttack 80010390 / SelectChaseAttack 80010F4C, ai.choose_target on ChooseTarget
// 8001E4C4 (the base-id swap of an extended fighter).
void Ai() {
    namespace ai = points::ai;
    constexpr uint32_t kFighter = 0x80300000u, kAi = 0x80310000u, kOpponent = 0x80320000u;
    const ai::Router router = [](uint32_t id, const std::function<bool(const std::string&)>& provided) {
        ai::Route route;
        const char* ids[] = {"vanilla:luf", "", "", "vanilla:uso"};
        if (id < 4 && ids[id][0] != '\0') route.stringId = ids[id];
        if (id == 0x21) {
            route.stringId = "t:uso";
            route.baseId = 3;
        }
        if (route.stringId.empty()) return route;
        if (provided(route.stringId)) route.key = route.stringId;
        else if (id == 0x21 && provided("vanilla:uso")) route.key = "vanilla:uso";
        return route;
    };
    int32_t seenId = -1;
    const auto setup = [&](uint32_t id, uint16_t isCpu) {
        Memory::Write32(kFighter + 0x1D8, kAi);
        Memory::Write32(kAi + 0x4, 1);
        Memory::Write32(kAi + 0x8, id);
        Memory::Write16(kAi + 0x18, isCpu);
        Memory::Write16(kAi + 0x1A, 2);
        Memory::Write16(kAi + 0x20, 0x33);
        Memory::Write32(kAi + 0x34, 0x7);
        Memory::Write32(kAi + 0x14, 0x5);
        Memory::Write32(kAi + 0x9C, kFighter);
        Memory::Write16(kOpponent + 0xAA, 0xD);
        // UpdateAiMan: a pending mode, then CpuAI::Update for a CPU; CpuAI::Update copies +0x190 to +0x192.
        g_bodyHooks[0x80020564u] = [](CpuContext* cpu) {
            const uint32_t a = Memory::Read32(cpu->gpr[3] + 0x1D8);
            if (Memory::Read16(a + 0x18) == 0) return;
            if (Memory::Read32(0x803F7E00u) != 0) {
                Memory::Write16(a + 0x190, static_cast<uint16_t>(Memory::Read32(0x803F7DF8u)));
                Memory::Write32(0x803F7E00u, 0);
            }
            CpuContext inner = *cpu;
            inner.gpr[3] = a;
            Call(0x800177A0u, inner);
        };
        g_bodyHooks[0x800177A0u] = [](CpuContext* cpu) { Memory::Write16(cpu->gpr[3] + 0x192, Memory::Read16(cpu->gpr[3] + 0x190)); };
        g_bodyHooks[0x80010390u] = [](CpuContext* cpu) {
            Memory::Write16(cpu->gpr[3] + 0x20, 5);
            Memory::Write32(cpu->gpr[3] + 0x34, 0xB);
            Memory::Write32(cpu->gpr[3] + 0x14, 0);
            cpu->gpr[3] = 1;
        };
        g_bodyHooks[0x80010F4Cu] = [](CpuContext* cpu) { cpu->gpr[3] = 0; };
        g_bodyHooks[0x8001E4C4u] = [&seenId](CpuContext* cpu) {
            seenId = static_cast<int32_t>(Memory::Read32(cpu->gpr[3] + 0x8));
            cpu->gpr[3] = seenId == 3 ? 1 : 0;
        };
        g_guestResults[0x800941A0u] = 1;
    };
    const auto update = [&] {
        CpuContext cpu = NewCpu();
        cpu.gpr[3] = kFighter;
        Call(0x80020564u, cpu);
    };
    const auto select = [&](uint32_t address) {
        CpuContext cpu = NewCpu();
        cpu.gpr[3] = kAi;
        cpu.gpr[4] = kOpponent;
        cpu.gpr[5] = 3;
        Call(address, cpu);
        return cpu.gpr[3];
    };
    const auto target = [&] {
        CpuContext cpu = NewCpu();
        cpu.gpr[3] = kAi;
        Call(0x8001E4C4u, cpu);
        return cpu.gpr[3];
    };

    // No subscriber: the game's pick; an extended fighter's ChooseTarget runs with its base's id, restored after.
    ai::detail::ResetAiForTesting();
    Boot(nullptr);
    ai::SetRouter(router);
    setup(0, 1);
    Check(select(0x80010390u) == 1 && Memory::Read16(kAi + 0x20) == 5 && Logged("body 80010390"),
          "ai: without a provider SelectAttack is the game's");
    setup(0x21, 1);
    Check(target() == 1 && seenId == 3 && Memory::Read32(kAi + 0x8) == 0x21 && ai::CountersOf(1).targetSwaps == 1,
          "ai: an extended fighter's ChooseTarget runs its base's case (AI_MAN +8 = 3, restored)");
    setup(0, 1);
    Check(target() == 0 && seenId == 0 && ai::CountersOf(1).targetCalls == 2, "ai: a vanilla fighter's ChooseTarget as it is");
    ai::SetRouter({});
    setup(0x21, 1);
    Check(target() == 0 && seenId == 0x21, "ai: without a router ChooseTarget sees the id as it is");

    // C++ providers: attack 1 / step 0xB for vanilla:luf, mode 4, Usopp's plan answered 0 (reaches t:uso, its base's key).
    int ticks = 0;
    std::string tickLine;
    ai::detail::ResetAiForTesting();
    Boot([&](OwnerId owner) {
        ai::tick.Subscribe(owner, [&](ai::Tick& t) {
            ++ticks;
            tickLine = t.fighterId + " P" + std::to_string(t.player) + " level " + std::to_string(t.level) + " mode " +
                       std::to_string(t.mode);
        });
        ai::choose_command.Provide(owner, "vanilla:luf", [](ai::ChooseCommand& c, const auto&) {
            return c.opponent == 0xD && c.arg == 3 && !c.chase ? ai::Command{1, 0xB} : ai::Command{-1, 0};
        });
        ai::select_mode.Provide(owner, "vanilla:luf", [](ai::SelectMode& c, const auto& vanilla) {
            return vanilla(c) == 7 ? 7 : 4;
        });
        ai::choose_target.Provide(owner, "vanilla:uso", [](ai::ChooseTarget&, const auto&) { return 0; });
    });
    ai::SetRouter(router);
    setup(0, 1);
    Check(select(0x80010390u) == 1 && Memory::Read16(kAi + 0x20) == 1 && Memory::Read32(kAi + 0x34) == 0xB &&
              Memory::Read32(kAi + 0x14) == 0 && !Logged("body 80010390"),
          "ai.choose_command: the answer { 1, 0xB } replaces the pick (the picker does not run)");
    setup(0, 1);
    Check(select(0x80010F4Cu) == 0 && Memory::Read16(kAi + 0x20) == 0x33 && Memory::Read32(kAi + 0x34) == 0x7 &&
              Memory::Read32(kAi + 0x14) == 0x5,
          "ai.choose_command: { attack = -1 } on a chase is no attack, the fields untouched");
    setup(0, 1);
    update();
    Check(ticks == 1 && Memory::Read16(kAi + 0x192) == 4 && Memory::Read16(kAi + 0x190) == 4 &&
              tickLine == "vanilla:luf P1 level 1 mode 4",
          ("ai.select_mode / ai.tick: mode 4, one tick after UpdateAiMan (" + tickLine + ")").c_str());
    // A pending mode 7 of SetAiMode is the game's request: vanilla() sees it.
    Memory::Write32(0x803F7DF8u, 7);
    Memory::Write32(0x803F7E00u, 1);
    update();
    Check(ticks == 2 && Memory::Read16(kAi + 0x192) == 7, "ai.select_mode: vanilla() is the pending mode the game applied");
    setup(0, 0);
    update();
    Check(ticks == 2, "ai.tick: a human fighter (AI_MAN +0x18 = 0) gets none");
    setup(0x21, 1);
    Check(target() == 0 && seenId == 0x21 && !Logged("body 8001E4C4"),
          "ai.choose_target: the base's provider answers for the extended fighter (the plan does not run)");

    // A C++ answer that is no pair, then one whose action the fighter has no entry for: the game's pick runs.
    ai::detail::ResetAiForTesting();
    Boot([&](OwnerId owner) {
        ai::choose_command.Provide(owner, "vanilla:luf", [](ai::ChooseCommand& c, const auto&) {
            return c.arg == 3 ? ai::Command{9, 0xB} : ai::Command{1, 0xB};
        });
    });
    ai::SetRouter(router);
    setup(0, 1);
    Check(select(0x80010390u) == 1 && Memory::Read16(kAi + 0x20) == 5 && Logged("body 80010390"),
          "ai.choose_command: an answer that is no pair runs the game's pick");
    setup(0, 1);
    g_guestResults[0x800941A0u] = 0;
    Check(select(0x80010F4Cu) == 0 && Logged("guest 800941A0(80300000,00000010)") && Logged("body 80010F4C"),
          "ai.choose_command: an action without an entry (HasActionEntry 0) runs the game's pick");
    Check(ai::FindPair(1, 0xB) != nullptr && ai::FindPair(1, 0xB)->action == 0x10 && ai::FindPair(7, 0xE)->action == 0xD &&
              ai::FindPair(8, 0xE) == nullptr,
          "ai: the pairs table");
    ai::SetRouter({});
    ai::detail::ResetAiForTesting();
}

int main() {
    try {
        InitMemory();
        Scene();
        SceneRingAndFrame();
        Card();
        Menu();
        MenuLists();
        StageList();
        CharacterList();
        Adventure();
        Battle();
        GfxAndInput();
        ModelOutlineMod();
        StageSwitches();
        StagePool();
        Ai();
        FighterParam();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FAIL: exception: %s (log: %s)\n", error.what(), Joined().c_str());
        return 1;
    }
    if (g_failures != 0) {
        std::fprintf(stderr, "%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("mod points tests passed\n");
    return 0;
}
