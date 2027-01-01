#pragma once

// The Command Chart of an extended fighter (docs/mod-system-phase6.md I9, step 8; design 12.2.3 "Command Chart"; vault
// references/command-charts).
//
// The chart has no data of its own: rows, buttons and arrows are main.dol tables, the same for every fighter. A fighter
// adds 27 name pictures (battle/pause/cmd_<code>.pac_eng, one TPL: 0-24 the names, 25 "Cannot be used.", 26 "? ? ?",
// C4, 23 px high) and the command ids of its support, Super and Secret rows (<code>_status.bin +0x12-+0x19, pack a).
// An extended fighter gets its names two ways, which combine:
//
//   - the file role command_chart (mods/chara_content.h, step 2): a whole cmd pack, a derived pack, or nothing (the
//     base's file served as battle/pause/cmd_x<id>.pac_eng);
//   - lang/ keys chart.<name>.0 ... chart.<name>.24 of the fighter's mod (<name> the registry name, "own" for
//     "chart-own:own"): each key that is there replaces that name with a picture of the text service
//     (mods/text_service.h), drawn with the game's pause font. 25 and 26 stay the file's. A key whose text the font
//     cannot draw is a report warning and that index keeps the file's picture.
//
// How the chart reaches its names (RQ7, Ghidra opga, read-only, 2027-01-01):
//   - PauseMenu::Init 80160CC0 opens a free texture group of 0x1B records (TexMan::Open(-1, 0x1B)), keeps it at pause
//     work +0xD4 and passes it with the paused player's fighter (BattleParam::GetPlayerCharacter) to
//     CommandListLoad::Init 80161F6C(fighter id, group) at 80160FF8 (load work +0 group s16, +4 fighter id);
//     CommandListLoad::Update 80161D70 reads battle/pause/cmd_%s.pac_%s (GetCharaCode of that id) and unpacks it into
//     the group; PauseMenu::Destroy 80160B7C closes the group (TexMan::Close of work +0xD4).
//   - CommandList::DrawRow 8016202C (called by the draw 80162E50 for each row, every frame) asks TexMan::Get(group,
//     index) for each name every time it draws; nothing caches a record. The support row's name is TexMan::Get(0xB,
//     0x86 + support id) (0xB:0xBC "Cannot be called." for no support): group 0xB, never the chart's group, so a
//     fighter's support row shows the vanilla support names (I14).
//   - the unpack asks TexMan::Get(group, i) too: TexMan::LoadGroup 802CCE24 (from the texture group hook of the load)
//     gets each record of the group and writes the image header into it (TexObj::AttachHeader, +0xC, +0x10, +0x12,
//     and +4 = the TPL block for image 0). Only lookups whose return address lies in DrawRow get a lang name, so the
//     unpack fills the game's records and never a runtime one (seen in runs: the first lookup of index 0 comes from
//     0x802CCED0, the first of DrawRow is index 25).
//
// So the runtime watches CommandListLoad::Init (the group and fighter of the chart being loaded) and PauseMenu::Destroy
// (the group is closed), and answers TexMan::Get(group, index) for the lang names of that fighter from the runtime tier
// of TexMan::Get (mods/texman_runtime.h) with a record of its own: the text picture's image entry with the size scaled
// to the chart's 23-px names (the label is 33 px high; DrawSpriteImage sizes the quad from record +0x10 / +0x12). A
// picture that cannot be drawn yet (the pause font not read) falls back to the file's record.
//
// Logged: "[mods] command chart 0x20 <id>: <n> name(s) from lang/ ..." at boot for a fighter with names; while the game
// runs, for an extended fighter: "[mods] command chart 0x20 <id>: loading battle/pause/cmd_x20.pac_eng into group
// 0x.. ...", "[mods] command chart 0x20 <id>: the chart draws (first name lookup: index <i>)", the first lookup of
// another caller ("lookup of index <i> from 0x... (not CommandList::DrawRow; the game's record)") and "[mods] command
// chart 0x20 <id>: name <i> from lang/ \"<text>\" (text picture 0x..., record 0x...)" once per index and pause.

#include "mods/loader.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mods::command_chart {

inline constexpr int kNames = 25;        // the name indexes lang/ may replace: 0-24
inline constexpr int kChartHeight = 23;  // the height of the chart's name pictures (cmd_<code>.pac_eng)
inline constexpr const char* kOwner = "runtime:command-chart";

// "chart.<fighter>.<index>".
std::string NameKey(std::string_view fighter, int index);
// The registry name of a string id: "own" for "chart-own:own".
std::string FighterName(std::string_view stringId);

struct Name {
    int index = 0;
    std::string key;
    std::string text;
};
// The keys chart.<fighter>.0 .. .24 that `get` answers, by index.
std::vector<Name> CollectNames(std::string_view fighter, const std::function<std::optional<std::string>(const std::string&)>& get);

// A text picture of width x height drawn at the chart names' height: {round(width * 23 / height), 23}.
struct Size {
    uint16_t width = 0, height = 0;
};
Size ChartSize(int width, int height);

// "0-24", "0-5, 19, 21-24".
std::string IndexList(const std::vector<int>& indexes);

// -------------------------------------------------------------------------------------------------- in the runtime

// The runtime-tier handlers on CommandListLoad::Init and PauseMenu::Destroy and the TexMan::Get answer (before the
// freeze; without a configured fighter every handler runs the layer under it).
void Attach();

struct Fighter {
    uint32_t id = 0;
    std::string stringId;
    std::string mod;
    bool fileRole = false;   // [files.menu] command_chart is set
};
// After the registries are planned (mods::Boot): the names of each added fighter from its mod's lang/ files, their
// text pictures, the report lines. Returns the stderr lines.
std::vector<std::string> Configure(const std::vector<Fighter>& fighters, std::vector<ReportLine>& report);

}  // namespace mods::command_chart
