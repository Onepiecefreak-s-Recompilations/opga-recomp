// Bundled mod cheats-menu: the Cheats item in the battle pause menu (on unless [mods] disabled or --disable-mod
// cheats-menu turns it off). Not in the game:
// the Dolphin patch BP-001 (programs/CheatsMenu/build.mjs, opga-work catalog bp-001-cheats-menu.md) done by the
// runtime on hook points instead of patched DOL words, so the translated game stays the retail main.dol. Game facts:
// vault entities/battle-pause-menu-and-cheats.
//
// The item opens a selector with five toggles: Infinite HP, Infinite Gauge, No Knockdown and Always Defense Break for
// player 1 (fighter 0), and Infinite time (a battle's time limit does not count down). A flips the highlighted one
// and keeps the selector open; B goes back. The flags live in guest RAM, all off at boot, and stay set from battle to
// battle.
//
// Guest memory: a block of the runtime arena in mod RAM (cheats_menu.h, mods/mod_ram.h), taken at subscribe, laid out
// as BP-001's data: flags, selector x offset, selector table, message records, TPL image entries / headers, the
// shared palette and the C4 label textures. The labels are made from the game's own menu-font words in RAM the
// first time the pause menu is built (hle/opga/cheats_labels.cpp), so no game art is shipped.
//
// Hook points: menu.texture (provider of the labels 0xB:0x100-0x105), menu.pause (list: item 8), menu.pause.input,
// menu.pause.selector, battle.tick, battle.damage, fighter.hit_reaction, battle.hit_result, battle.clock.
#include "cheats_menu.h"

#include "hle/opga/cheats_labels.h"
#include "hle/opga/guest_call.h"
#include "memory.h"
#include "mods/bundled.h"
#include "mods/mod_ram.h"
#include "mods/points/battle.h"
#include "mods/points/fighter.h"
#include "mods/points/menu.h"
#include "runtime_log.h"

#include <array>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

// Its own namespace: the runtime's unity build may put two bundled mods into one translation unit.
namespace bundled_cheats_menu {
namespace {

namespace battle = mods::points::battle;
namespace fighter = mods::points::fighter;
namespace menu = mods::points::menu;

using CheatsLabels::kHeight;

// "time" in lower case: the game's menu-font words have no capital T (cheats_labels.cpp SourceWords).
constexpr const char* kCheats[] = {"Infinite HP", "Infinite Gauge", "No Knockdown", "Always Defense Break", "Infinite time"};
constexpr uint32_t kCheatCount = 5;
constexpr uint32_t kLabelCount = 1 + 2 * kCheatCount;  // 0 "Cheats", 1 + 2i "<cheat i>: Off", 2 + 2i "...: On"
enum Cheat : uint32_t { kInfiniteHp = 0, kInfiniteGauge = 1, kNoKnockdown = 2, kDefenseBreak = 3, kInfiniteTime = 4 };

constexpr uint32_t kGroupMenu = 0xB;        // message group of the pause menu's pre-rendered words
constexpr uint32_t kMsgCheats = 0x100;      // our records: 0x100 "Cheats", 0x101 + i cheat i (Off / On by its flag)
constexpr uint32_t kItemCheats = 8;         // pause item type 8 (the unused "Vibration" slot, no case in the dispatch)
constexpr uint32_t kItemLabelTable = 0x803118B8;  // u16 message per item type (main.dol data)
constexpr uint32_t kActionFirst = 0x10;     // selector action 0x10 + i toggles cheat i
constexpr uint32_t kMessageGroups = 0x803E3248;   // *(*(kMessageGroups + 4 * group)) + index * 0x18 = record
constexpr uint32_t kFighters = 0x803F7E18;  // fighter i = *(kFighters + 4i) (r13-0x7F88)
constexpr uint32_t kPads = 0x80392430;      // per player, stride 0x34: +8 trigger (0x8000 A, 0x40 START, 0x10000 B), +0x10 repeat

// Block layout (offsets from CheatsMenu::BlockBase(), as BP-001's section after its code, with room for 8 flag bytes).
constexpr uint32_t kOffFlags = 0x0;
constexpr uint32_t kOffXOffset = 0x8;
constexpr uint32_t kOffTable = 0xC;
static_assert(kCheatCount <= kOffXOffset - kOffFlags, "one flag byte per cheat");
constexpr uint32_t kOffRecords = kOffTable + kCheatCount * 12;
constexpr uint32_t kOffImageEntries = kOffRecords + kLabelCount * 0x18;
constexpr uint32_t kOffTexHeaders = kOffImageEntries + kLabelCount * 8;
constexpr uint32_t kOffPalHeader = kOffTexHeaders + kLabelCount * 0x24;
constexpr uint32_t kOffPalette = (kOffPalHeader + 0xC + 31) & ~31u;
constexpr uint32_t kOffTextures = kOffPalette + 32;

uint32_t Block(uint32_t offset) { return CheatsMenu::BlockBase() + offset; }
bool Flag(uint32_t cheat) { return Memory::Read8(Block(kOffFlags + cheat)) != 0; }

// The first few times each cheat changes something, for the log (a run shows the cheats at work).
void Note(uint32_t cheat, const char* what) {
    static uint32_t counts[kCheatCount] = {};
    if (cheat < kCheatCount && counts[cheat]++ < 3) RT_LOG(RT_TAG_HLE) << "cheats_menu: " << kCheats[cheat] << ": " << what << std::endl;
}

// 0 nothing yet, 1 ready, -1 the labels could not be made (the item stays out of the menu).
int g_state = 0;

uint32_t MenuRecord(uint32_t index) {
    const uint32_t table = Memory::Read32(kMessageGroups + 4 * kGroupMenu);
    if (table == 0) return 0;
    const uint32_t records = Memory::Read32(table);
    return records ? records + index * 0x18 : 0;
}

// One word of the game's pause font: record -> image entry {image header, palette header}; C4, 33 px high.
bool ReadWord(uint32_t message, const char* text, CheatsLabels::SourceWord& out) {
    const uint32_t record = MenuRecord(message);
    if (!record) return false;
    const uint32_t entry = Memory::Read32(record);
    if (!entry) return false;
    const uint32_t header = Memory::Read32(entry), palette = Memory::Read32(entry + 4);
    if (!header || !palette) return false;
    const int h = Memory::Read16(header), w = Memory::Read16(header + 2);
    const uint32_t format = Memory::Read32(header + 4), data = Memory::Read32(header + 8);
    if (h != kHeight || w <= 0 || w > 1024 || format != 8 || !data) return false;
    out.text = text;
    out.width = w;
    out.indices.assign(static_cast<size_t>(w) * h, 0);
    const int tw = (w + 7) / 8, th = (h + 7) / 8;
    uint32_t p = data;
    for (int ty = 0; ty < th; ++ty)
        for (int tx = 0; tx < tw; ++tx)
            for (int y = 0; y < 8; ++y)
                for (int x = 0; x < 8; x += 2) {
                    const uint8_t b = Memory::Read8(p++);
                    const int X = tx * 8 + x, Y = ty * 8 + y;
                    if (Y < h) {
                        if (X < w) out.indices[Y * w + X] = b >> 4;
                        if (X + 1 < w) out.indices[Y * w + X + 1] = b & 15;
                    }
                }
    const uint32_t entries = Memory::Read16(palette), paletteData = Memory::Read32(palette + 8);
    if (entries < 16 || !paletteData) return false;
    out.palette.clear();
    for (uint32_t k = 0; k < 16; ++k) out.palette.push_back(Memory::Read16(paletteData + 2 * k));
    return true;
}

void WriteBytes(uint32_t address, const std::vector<uint8_t>& bytes) {
    for (size_t i = 0; i < bytes.size(); ++i) Memory::Write8(address + static_cast<uint32_t>(i), bytes[i]);
}

// Builds the block once, the first time the pause menu is built (the font words are in RAM then).
bool EnsureReady() {
    if (g_state != 0) return g_state > 0;
    std::vector<CheatsLabels::SourceWord> words;
    for (const auto& spec : CheatsLabels::SourceWords()) {
        CheatsLabels::SourceWord word;
        if (ReadWord(spec.message, spec.text, word)) words.push_back(std::move(word));
    }
    if (words.empty()) return false;  // the menu font is not loaded yet: try again next time
    const CheatsLabels::Builder builder(words);
    std::vector<std::string> texts{"Cheats"};
    for (const char* name : kCheats) {
        texts.push_back(std::string(name) + ": Off");
        texts.push_back(std::string(name) + ": On");
    }
    std::vector<CheatsLabels::Label> labels;
    uint32_t end = kOffTextures;
    for (const auto& text : texts) {
        auto label = builder.Render(text);
        if (!label) {
            RT_LOG(RT_TAG_HLE) << "cheats_menu: no glyph for \"" << text << "\" in the game's menu font ("
                               << words.size() << " words read); the Cheats item stays out" << std::endl;
            g_state = -1;
            return false;
        }
        end = (end + 31) & ~31u;
        end += static_cast<uint32_t>(label->c4.size());
        labels.push_back(std::move(*label));
    }
    if (end > CheatsMenu::kBlockSize) {
        RT_LOG(RT_TAG_HLE) << "cheats_menu: labels need 0x" << std::hex << end << " bytes, the block has 0x"
                           << CheatsMenu::kBlockSize << std::dec << "; the Cheats item stays out" << std::endl;
        g_state = -1;
        return false;
    }

    // selector x offset: left of the pause column (the game's own submenus use 0.25 from r2-0x5280)
    float xOffset = -0.08f;
    uint32_t xBits;
    std::memcpy(&xBits, &xOffset, 4);
    Memory::Write32(Block(kOffXOffset), xBits);
    // selector entries {action, message << 16, enabled}
    for (uint32_t i = 0; i < kCheatCount; ++i) {
        Memory::Write32(Block(kOffTable + i * 12), kActionFirst + i);
        Memory::Write32(Block(kOffTable + i * 12 + 4), (kMsgCheats + 1 + i) << 16);
        Memory::Write32(Block(kOffTable + i * 12 + 8), 1);
    }
    // shared palette: TPL CLUT header {u16 entries, u8 unpacked, pad, u32 format RGB5A3, u32 data}
    Memory::Write16(Block(kOffPalHeader), 16);
    Memory::Write8(Block(kOffPalHeader + 2), 1);
    Memory::Write8(Block(kOffPalHeader + 3), 0);
    Memory::Write32(Block(kOffPalHeader + 4), 2);
    Memory::Write32(Block(kOffPalHeader + 8), Block(kOffPalette));
    const auto& palette = CheatsLabels::Palette();
    for (uint32_t k = 0; k < 16; ++k) Memory::Write16(Block(kOffPalette + 2 * k), palette[k]);
    uint32_t at = kOffTextures;
    for (uint32_t i = 0; i < kLabelCount; ++i) {
        at = (at + 31) & ~31u;
        const auto& label = labels[i];
        const uint32_t header = Block(kOffTexHeaders + i * 0x24), entry = Block(kOffImageEntries + i * 8);
        const uint32_t record = Block(kOffRecords + i * 0x18);
        for (uint32_t k = 0; k < 0x24; k += 4) Memory::Write32(header + k, 0);
        // TPL image header like the game's own message textures: C4, clamp, linear, unpacked
        Memory::Write16(header, kHeight);
        Memory::Write16(header + 2, static_cast<uint16_t>(label.width));
        Memory::Write32(header + 4, 8);
        Memory::Write32(header + 8, Block(at));
        Memory::Write32(header + 0x14, 1);
        Memory::Write32(header + 0x18, 1);
        Memory::Write32(header + 0x20, 1);
        Memory::Write32(entry, header);
        Memory::Write32(entry + 4, Block(kOffPalHeader));
        // message record {image entry, TPL base (0: not the owner), 0, u32 format 8, u16 W, u16 H, 0}
        for (uint32_t k = 0; k < 0x18; k += 4) Memory::Write32(record + k, 0);
        Memory::Write32(record, entry);
        Memory::Write32(record + 0xC, 8);
        Memory::Write16(record + 0x10, static_cast<uint16_t>(label.width));
        Memory::Write16(record + 0x12, kHeight);
        WriteBytes(Block(at), label.c4);
        at += static_cast<uint32_t>(label.c4.size());
    }
    // The flags start off; the block is outside every game heap, so they keep their value from battle to battle.
    for (uint32_t i = kOffFlags; i < kOffXOffset; ++i) Memory::Write8(Block(i), 0);
    // pause item type 8 shows "Cheats" (main.dol's label for it is message 0x56 "Vibration")
    Memory::Write16(kItemLabelTable + 2 * kItemCheats, kMsgCheats);
    g_state = 1;
    RT_LOG(RT_TAG_HLE) << "cheats_menu: " << kLabelCount << " labels made from " << words.size()
                       << " words of the game's menu font; block 0x" << std::hex << CheatsMenu::BlockBase()
                       << "-0x" << Block(at) << std::dec << std::endl;
    return true;
}


// ------------------------------------------------------------------------------------------------------- the menu

// (1) menu.texture, TexMan::Get 802CC200(group, index): group 0xB, index 0x100..0x100 + kCheatCount -> our records.
uint32_t ProvideLabel(menu::Texture& lookup, const menu::TexturePoint::Vanilla& vanilla) {
    if (!(CheatsMenu::Enabled() && g_state > 0)) return vanilla(lookup);
    uint32_t label = 0;
    if (lookup.index > static_cast<int32_t>(kMsgCheats)) {
        const uint32_t cheat = static_cast<uint32_t>(lookup.index) - kMsgCheats - 1;
        label = 1 + 2 * cheat + (Flag(cheat) ? 1 : 0);
    }
    return Block(kOffRecords + label * 0x18);
}

// (2) menu.pause, PauseMenu::BuildItemList 8015F70C(work): item 8 (Cheats) after the mode's items. The group's
// adapter writes the list back and lays the rows out again.
void AddCheatsItem(menu::Pause&, menu::PauseList::Edit& edit) {
    if (!CheatsMenu::Enabled() || !EnsureReady() || edit.Items().size() >= 8) return;
    edit.Add("cheats-menu.cheats", kItemCheats);
}

// (3) menu.pause.input, PauseMenu::Update 8015FBA8(task): A on item 8 opens the selector with the cheat table. Item 8
// has no case in the game's switch, so it falls to the common end (801602F8): with +0x30C set it confirms (sound 1,
// +0xF0 = 0, +0x358 = 8), as for the game's own selectors. The selector opens first, on exactly the frame the game
// takes its A path (work +0xE8 == 0, +0xF0 != 0, +0xE4 == 0, trigger A without START, the cursor object ready), then
// the game's update runs.
void OnPauseInput(menu::PauseTask& pause) {
    CpuContext* ctx = pause.cpu;
    const uint32_t task = pause.task;
    const uint32_t work = task ? Memory::Read32(task + 0x14) : 0;
    if (!(CheatsMenu::Enabled() && g_state > 0 && work && Memory::Read32(work + 0xE8) == 0 &&
          Memory::Read32(work + 0xF0) != 0 && Memory::Read32(work + 0xE4) == 0)) {
        return;
    }
    const uint32_t player = Memory::Read32(work + 4);
    const uint32_t trigger = Memory::Read32(kPads + 0x34 * player + 8);
    const int16_t cursor = static_cast<int16_t>(Memory::Read16(work + 2));
    if ((trigger & 0x8000) && !(trigger & 0x40) && cursor >= 0 && cursor < 8 &&
        Memory::Read32(work + 0x310 + 4 * static_cast<uint32_t>(cursor)) == kItemCheats &&
        OpgaGuest::Call(*ctx, 0x8016E890, {Memory::Read32(work + 0x354)}) != 0) {
        const uint32_t xBits = Memory::Read32(Block(kOffXOffset));
        float xOffset;
        std::memcpy(&xOffset, &xBits, 4);
        // FUN_8015F4BC(f1 x offset, task, player, table, count, pos, initial cursor, cursor object)
        const uint32_t selector = OpgaGuest::Call(*ctx, 0x8015F4BC,
            {task, player, Block(kOffTable), kCheatCount, work + (static_cast<uint32_t>(cursor) + 1) * 0xC + 0x5C, 0,
             work + 0x338},
            {static_cast<double>(xOffset)});
        Memory::Write32(work + 0x30C, selector);
    }
}

// (4) menu.pause.selector, PauseMenuSelect::Update 8015EA5C(task): A on an entry with action 0x10 + i toggles cheat i
// and keeps the selector open. The game's A path (work +0x18 != 0, +0x1C == 0, trigger A) would close it with that
// action; the before half flips the flag and hides this frame's trigger / repeat words from the game (it then only
// highlights and lays the entries out), the after half puts them back and plays the confirm sound the game plays for
// A (FUN_800A6040(1), FUN_800A75A8(0, 1)).
struct SelectorInput {
    bool taken = false;
    uint32_t pad = 0, trigger = 0, repeat = 0;
} g_selector;  // before half -> after half

void BeforeSelector(menu::PauseTask& selector) {
    g_selector = SelectorInput{};
    const uint32_t task = selector.task;
    const uint32_t work = task ? Memory::Read32(task + 0x14) : 0;
    if (!(CheatsMenu::Enabled() && g_state > 0 && work && Memory::Read32(work + 0x18) != 0 &&
          Memory::Read32(work + 0x1C) == 0)) {
        return;
    }
    const uint32_t pad = kPads + 0x34 * Memory::Read32(work);
    const uint32_t cursor = Memory::Read32(work + 0xC);
    const uint32_t action = cursor < 0x20 ? Memory::Read32(work + 0x4F8 + 0xC * cursor) : 0;
    if (!((Memory::Read32(pad + 8) & 0x8000) && action >= kActionFirst && action < kActionFirst + kCheatCount)) return;
    const uint32_t flag = Block(kOffFlags + action - kActionFirst);
    Memory::Write8(flag, Memory::Read8(flag) ^ 1);
    RT_LOG(RT_TAG_HLE) << "cheats_menu: " << kCheats[action - kActionFirst] << (Memory::Read8(flag) ? " on" : " off") << std::endl;
    g_selector = SelectorInput{true, pad, Memory::Read32(pad + 8), Memory::Read32(pad + 0x10)};
    Memory::Write32(pad + 8, 0);
    Memory::Write32(pad + 0x10, 0);
}

void AfterSelector(menu::PauseTask& selector) {
    const SelectorInput input = g_selector;
    g_selector = SelectorInput{};
    if (!input.taken) return;
    Memory::Write32(input.pad + 8, input.trigger);
    Memory::Write32(input.pad + 0x10, input.repeat);
    OpgaGuest::Call(*selector.cpu, 0x800A6040, {1});
    OpgaGuest::Call(*selector.cpu, 0x800A75A8, {0, 1});
}

// ------------------------------------------------------------------------------------------------------ the cheats

// (5) battle.tick, BattleMain::Update 800A2EBC: Infinite HP refills P1, Infinite Gauge fills P1's skill charges.
void OnBattleTick(battle::Tick& tick) {
    if (!(CheatsMenu::Enabled() && g_state > 0 && (Flag(kInfiniteHp) || Flag(kInfiniteGauge)))) return;
    const uint32_t fighter = Memory::Read32(kFighters);
    if (!fighter || (Memory::Read32(fighter + 0x38) & 5) != 5) return;
    const uint32_t cp = Memory::Read32(fighter + 0x1E8);  // CHARAPARAM
    if (!cp) return;
    const int16_t taken = static_cast<int16_t>(Memory::Read16(cp + 0x122));
    const int16_t maxHp = static_cast<int16_t>(Memory::Read16(cp + 0x120));
    if (Flag(kInfiniteHp) && taken < maxHp) {  // a fighter already KO'd is left alone
        if (taken != 0) Note(kInfiniteHp, "P1 HP refilled");
        Memory::Write16(cp + 0x122, 0);
        Memory::Write16(cp + 0x124, static_cast<uint16_t>(maxHp));
    }
    if (Flag(kInfiniteGauge)) OpgaGuest::Call(*tick.cpu, 0x800928F8, {cp, 3});  // +3, capped at the maximum
}

// (6) battle.damage, CharaParam::ChangeHp 80092F88(cp, amount, ...): damage taken -= amount, so a negative amount is
// damage. Infinite HP turns P1's negative amounts into 0.
void BeforeDamage(battle::Damage& damage) {
    const uint32_t cp = damage.cp;
    if (CheatsMenu::Enabled() && g_state > 0 && cp && Memory::Read16(cp + 0x132) == 0 && Flag(kInfiniteHp) &&
        static_cast<int16_t>(damage.amount) < 0) {
        Note(kInfiniteHp, "P1 damage set to 0");
        damage.amount = 0;
    }
}

// (7) No Knockdown, fighter.hit_reaction on CharaDamage::DamageMain 8003EA30(fighter): the hit-reaction state. When a
// hit is pending (FUN_8004558C: the byte at *(r13-0x7824) = *(0x803F857C) without bit 0x40), it picks the reaction
// +0x68F4 inline from +0x1FD8 (the attack's reaction), forced to 10 by +0x22C & 0x20000, raised to 0xD by the stun
// meter (+0x2040 > 0x31CD on 10) or the three-hit counter (s8 +0x2076[s8 +0x2075] > 2); in the air (+0x2A8 & 0x40
// clear) a 0xB / 0xC also knocks down, any other reaction becomes 6. Before the game runs, a pending hit on fighter 0
// gets those inputs set to a flinch: +0x1FD8 = 2 (2 on the ground, 6 in the air, BP-001's choice), the 0x20000 /
// 0x80000 bits of +0x22C cleared, a full three-hit counter reset, the knockback vector source +0x1FE8..+0x1FF0 zeroed
// (restored after, with +0x1FD8). The game then runs its own path for that reaction. A hit that KOs is left alone, as
// BP-001 did: the KO is predicted from P1's HP (CHARAPARAM +0x120 max, +0x122 taken) and the hit's damage (s16
// +0x2028).
struct Flinch {
    bool active = false;
    uint32_t fighter = 0, reaction = 0;
    uint32_t vector[3] = {};
} g_flinch;  // before half -> after half

void BeforeHitReaction(fighter::HitReaction& hit) {
    g_flinch = Flinch{};
    const uint32_t fighter = hit.fighter;
    if (!(CheatsMenu::Enabled() && g_state > 0 && fighter && Flag(kNoKnockdown) && Memory::Read32(fighter + 8) == 0)) return;
    const uint32_t pending = Memory::Read32(0x803F857C);
    const uint32_t cp = Memory::Read32(fighter + 0x1E8);
    if (!(pending && !(Memory::Read8(pending) & 0x40) && cp)) return;
    const uint32_t reaction = Memory::Read32(fighter + 0x1FD8);
    const bool air = (Memory::Read32(fighter + 0x2A8) & 0x40) == 0;
    const uint32_t flags = Memory::Read32(fighter + 0x22C);
    const int8_t slot = static_cast<int8_t>(Memory::Read8(fighter + 0x2075));
    const bool counterFull = slot >= 0 && static_cast<int8_t>(Memory::Read8(fighter + 0x2076 + slot)) >= 2;
    bool knockdown = reaction == 9 || reaction == 10 || reaction == 0xD || (air && (reaction == 0xB || reaction == 0xC)) ||
                     (flags & 0x20000) || counterFull;
    if (knockdown) {
        const int32_t maxHp = static_cast<int16_t>(Memory::Read16(cp + 0x120));
        const int32_t taken = static_cast<int16_t>(Memory::Read16(cp + 0x122));
        const int32_t damage = Flag(kInfiniteHp) ? 0 : -static_cast<int16_t>(Memory::Read16(fighter + 0x2028));
        if (maxHp - (taken - damage) < 1) knockdown = false;  // KO: the game's own reaction
    }
    if (!knockdown) return;
    Note(kNoKnockdown, "P1 knockdown turned into a flinch");
    g_flinch.active = true;
    g_flinch.fighter = fighter;
    g_flinch.reaction = reaction;
    for (uint32_t k = 0; k < 3; ++k) g_flinch.vector[k] = Memory::Read32(fighter + 0x1FE8 + 4 * k);
    Memory::Write32(fighter + 0x1FD8, 2);
    Memory::Write32(fighter + 0x22C, flags & ~(0x20000u | 0x80000u));
    if (counterFull) Memory::Write8(fighter + 0x2076 + slot, 0xFF);  // the hit's increment makes it 0
    for (uint32_t k = 0; k < 3; ++k) Memory::Write32(fighter + 0x1FE8 + 4 * k, 0);
}

void AfterHitReaction(fighter::HitReaction&) {
    const Flinch flinch = g_flinch;
    g_flinch = Flinch{};
    if (!flinch.active) return;
    Memory::Write32(flinch.fighter + 0x1FD8, flinch.reaction);
    for (uint32_t k = 0; k < 3; ++k) Memory::Write32(flinch.fighter + 0x1FE8 + 4 * k, flinch.vector[k]);
}

// (8) Always Defense Break, battle.hit_result on HitContMan::ResolveHitResult 800543A0(defender hit object, hit info):
// the hit result +0x80 is chosen inline (80054714-80054810) from the attack (atk = *(info), type *(atk)): 4 for a type
// 5 / 6 / 0xB / 0xC hit on a defender with +0x34 & 0x2000, 5 for types 0xD / 0x16 / 0x17, 0 if not guarding (+0x3C &
// 2 clear), then 1 - the game's own guard break - when the attack has +0xC & 1, else 6 (+0xC & 2) or 2 / 3 (guard).
// When player 1's fighter is the hitter (*(info + 4): +8 == 1 fighter, +0xC == 0 player 1) and the defender guards,
// the before half sets the attack's guard-break bit (and for a result-4 hit makes the defender a plain guard) for the
// call, so the game picks 1 and runs its own guard break; the after half puts the bits back.
struct GuardBreak {
    bool active = false, result4 = false;
    uint32_t defender = 0, attack = 0, attackFlags = 0, d34 = 0, d3c = 0;
} g_guardBreak;  // before half -> after half

void BeforeHitResult(battle::HitResult& hit) {
    g_guardBreak = GuardBreak{};
    const uint32_t defender = hit.defender, info = hit.info;
    const uint32_t attack = info ? Memory::Read32(info) : 0, hitter = info ? Memory::Read32(info + 4) : 0;
    if (!(CheatsMenu::Enabled() && g_state > 0 && Flag(kDefenseBreak) && defender && attack && hitter &&
          Memory::Read32(hitter + 8) == 1 && Memory::Read32(hitter + 0xC) == 0)) {
        return;
    }
    const uint32_t type = Memory::Read32(attack), attackFlags = Memory::Read32(attack + 0xC);
    const uint32_t d34 = Memory::Read32(defender + 0x34), d3c = Memory::Read32(defender + 0x3C);
    const bool result4 = (d34 & 0x2000) && (type == 5 || type == 6 || type == 0xB || type == 0xC);
    const bool special = type == 0 || type == 2 || type == 0xD || type == 0x16 || type == 0x17;
    if (special || (attackFlags & 3) || (!result4 && !(d3c & 2))) return;
    Note(kDefenseBreak, "P1's guarded hit turned into a guard break");
    g_guardBreak = GuardBreak{true, result4, defender, attack, attackFlags, d34, d3c};
    Memory::Write32(attack + 0xC, attackFlags | 1);
    if (result4) {
        Memory::Write32(defender + 0x34, d34 & ~0x2000u);
        Memory::Write32(defender + 0x3C, d3c | 2);
    }
}

void AfterHitResult(battle::HitResult&) {
    const GuardBreak g = g_guardBreak;
    g_guardBreak = GuardBreak{};
    if (!g.active) return;
    Memory::Write32(g.attack + 0xC, (Memory::Read32(g.attack + 0xC) & ~1u) | (g.attackFlags & 1));
    if (g.result4) {
        Memory::Write32(g.defender + 0x34, Memory::Read32(g.defender + 0x34) | (g.d34 & 0x2000));
        Memory::Write32(g.defender + 0x3C, (Memory::Read32(g.defender + 0x3C) & ~2u) | (g.d3c & 2));
    }
}

// (9) Infinite time, battle.clock on BattleMain::UpdateTimer 800A2C38(round controller): the battle clock. Unless
// param-block flags 0x7E / 0x10 / 0x8000000 (no limit) are set or the time is already below 0, it subtracts 10/9
// (0x803FA180) from the remaining time, a float at controller +0xC, copies it to param +0x194 (*(0x803F85A0)), shows
// (int) of it on the HUD clock, and at <= 0 ends the round (time up). Every timed rule that ends on the clock reads it
// through here or +0x194. With the cheat on, the before half adds the step, so the game runs its own tick (HUD
// refresh, no time up) on an unchanged time; the after half puts the exact value back at +0xC and +0x194.
constexpr uint32_t kClockStep = 0x803FA180;   // float 10/9 per tick
constexpr uint32_t kBattleParams = 0x803F85A0; // battle parameter block pointer (r13-0x7800)

float ReadFloat(uint32_t address) { const uint32_t bits = Memory::Read32(address); float f; std::memcpy(&f, &bits, 4); return f; }
uint32_t FloatBits(float f) { uint32_t b; std::memcpy(&b, &f, 4); return b; }

struct HeldClock {
    bool active = false;
    uint32_t controller = 0, savedBits = 0, raisedBits = 0;
    float saved = 0.0f;
} g_clock;  // before half -> after half

void BeforeClock(battle::Clock& clock) {
    g_clock = HeldClock{};
    const uint32_t ctrl = clock.controller;
    if (!(CheatsMenu::Enabled() && g_state > 0 && ctrl && Flag(kInfiniteTime))) return;
    const uint32_t savedBits = Memory::Read32(ctrl + 0xC);
    float saved;
    std::memcpy(&saved, &savedBits, 4);
    if (!(saved >= 0.0f)) return;  // time already up (or NaN): the game's own path
    const float raised = saved + ReadFloat(kClockStep);
    Memory::Write32(ctrl + 0xC, FloatBits(raised));
    g_clock = HeldClock{true, ctrl, savedBits, FloatBits(raised), saved};
}

void AfterClock(battle::Clock&) {
    const HeldClock held = g_clock;
    g_clock = HeldClock{};
    if (!held.active) return;
    const bool ticked = Memory::Read32(held.controller + 0xC) != held.raisedBits;
    Memory::Write32(held.controller + 0xC, held.savedBits);
    if (ticked) {
        const uint32_t params = Memory::Read32(kBattleParams);
        if (params) Memory::Write32(params + 0x194, held.savedBits);
        Note(kInfiniteTime, ("battle clock held at " + std::to_string(static_cast<int>(held.saved))).c_str());
    }
}

void Subscribe(mods::OwnerId owner) {
    // The block (flags, selector table, labels) in the runtime arena; without it the item stays out.
    const uint32_t block = mods::modram::Allocate(CheatsMenu::kBlockSize, "cheats-menu", "flags, selector table, labels");
    if (block == 0) return;
    CheatsMenu::BlockAddress().store(block, std::memory_order_relaxed);
    CheatsMenu::ModOn().store(true, std::memory_order_relaxed);
    for (uint32_t index = kMsgCheats; index <= kMsgCheats + kCheatCount; ++index) {
        menu::texture.Provide(owner, menu::TextureKey(static_cast<int32_t>(kGroupMenu), static_cast<int32_t>(index)),
                              &ProvideLabel);
    }
    menu::pause.Subscribe(owner, &AddCheatsItem);
    menu::pauseInput.Subscribe(owner, &OnPauseInput);
    menu::pauseSelector.Subscribe(owner, &BeforeSelector, &AfterSelector);
    battle::tick.Subscribe(owner, &OnBattleTick);
    battle::damage.Subscribe(owner, &BeforeDamage, nullptr);
    fighter::hitReaction.Subscribe(owner, &BeforeHitReaction, &AfterHitReaction);
    battle::hitResult.Subscribe(owner, &BeforeHitResult, &AfterHitResult);
    battle::clock.Subscribe(owner, &BeforeClock, &AfterClock);
}

}  // namespace
}  // namespace bundled_cheats_menu

OPGA_BUNDLED_MOD("cheats-menu", "Cheats menu", bundled_cheats_menu::Subscribe);
