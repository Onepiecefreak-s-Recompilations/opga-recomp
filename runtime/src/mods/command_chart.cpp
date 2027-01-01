// The Command Chart of an extended fighter in the game (mods/command_chart.h; docs/mod-system-phase6.md I9, step 8):
// the runtime-tier handlers on CommandListLoad::Init and PauseMenu::Destroy, and the TexMan::Get answer of the chart's
// group.
#include "mods/command_chart.h"

#include "memory.h"
#include "mods/boot.h"
#include "mods/hook_hub.h"
#include "mods/mod_ram.h"
#include "mods/sites.h"
#include "mods/texman_runtime.h"
#include "mods/text_service.h"

#include <atomic>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

OPGA_SITE(game_CommandListLoad__Init)  // 80161F6C
OPGA_SITE(game_PauseMenu__Destroy)     // 80160B7C

namespace mods::command_chart {
namespace {

constexpr uint32_t kFirstExtended = 0x20;
// CommandList::DrawRow 8016202C-80162B7C: the chart's draw of one row, the only caller whose lookups get a lang name.
// The chart's unpack (CommandListLoad::Update's texture group hook) also asks TexMan::Get for the group's records while
// it attaches the file's image headers to them; those must reach the game's records.
constexpr uint32_t kDrawRowFirst = 0x8016202C, kDrawRowEnd = 0x80162B7C;

struct Chart {
    uint32_t id = 0;
    std::string stringId;
    std::map<int32_t, uint32_t> pictures;  // name index -> text picture
};

// Written by Configure before the game runs; read on the game thread.
std::vector<Chart> g_charts;
std::atomic<bool> g_configured{false};

// The chart being loaded or shown (game thread only): CommandListLoad::Init sets it, PauseMenu::Destroy clears it.
struct Open {
    int32_t group = -1;
    const Chart* chart = nullptr;
    bool drawn = false;
    bool unready = false;
    bool otherNoted = false;
    std::set<int32_t> served;
};
Open g_open;
std::map<uint32_t, uint32_t> g_records;  // text picture -> the chart-sized record in mod RAM

uint32_t R32(uint32_t a) {
    uint32_t v = 0;
    return Memory::TryRead32(a, v) ? v : 0;
}

uint16_t R16(uint32_t a) { return Memory::Read16(a); }  // a text picture's record (mod RAM)

void Line(const char* format, const Chart& chart, const std::string& rest) {
    std::fprintf(stderr, format, chart.id, chart.stringId.c_str(), rest.c_str());
    std::fflush(stderr);
}

std::string Hex(uint32_t v) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%X", v);
    return text;
}

// The text picture's record with the chart names' size: +0 the picture's image entry, +0xC its format, +0x10 / +0x12
// the scaled width and 23, +0x14 tag 0 (the layout of mods/text_service.h's records). 0 while the picture cannot be
// drawn (the pause font not read yet).
uint32_t ChartRecord(uint32_t picture) {
    if (const auto known = g_records.find(picture); known != g_records.end()) return known->second;
    const uint32_t source = text::Record(picture);
    if (source == 0) return 0;
    const Size size = ChartSize(R16(source + 0x10), R16(source + 0x12));
    const std::optional<text::Picture> info = text::Find(picture);
    const uint32_t record = modram::AllocateQuiet(0x18, kOwner, "chart name \"" + (info ? info->text : std::string()) + "\"");
    if (record == 0) return 0;
    Memory::Write32(record, R32(source));
    Memory::Write32(record + 4, 0);
    Memory::Write32(record + 8, 0);
    Memory::Write32(record + 0xC, R32(source + 0xC));
    Memory::Write16(record + 0x10, size.width);
    Memory::Write16(record + 0x12, size.height);
    Memory::Write32(record + 0x14, 0);
    g_records[picture] = record;
    RecordModRam();
    return record;
}

// TexMan::Get(group, index) of the chart's group for a lang name (mods/texman_runtime.h); 0 for every other lookup.
uint32_t ChartName(int32_t group, int32_t index, uint32_t caller) {
    if (g_open.chart == nullptr || group != g_open.group) return 0;
    const Chart& chart = *g_open.chart;
    if (caller < kDrawRowFirst || caller >= kDrawRowEnd) {
        if (!g_open.otherNoted) {
            g_open.otherNoted = true;
            Line("[mods] command chart 0x%02X %s: %s\n", chart,
                 "lookup of index " + std::to_string(index) + " from " + Hex(caller) + " (not CommandList::DrawRow; the game's record)");
        }
        return 0;
    }
    if (!g_open.drawn) {
        g_open.drawn = true;
        Line("[mods] command chart 0x%02X %s: the chart draws (first name lookup: index %s)\n", chart, std::to_string(index));
    }
    const auto found = chart.pictures.find(index);
    if (found == chart.pictures.end()) return 0;
    const uint32_t record = ChartRecord(found->second);
    if (record == 0) {
        if (!g_open.unready) {
            g_open.unready = true;
            Line("[mods] command chart 0x%02X %s: %s\n", chart, "the text pictures cannot be drawn yet (the pause font is not read); the file's names");
        }
        return 0;
    }
    if (g_open.served.insert(index).second) {
        const std::optional<text::Picture> info = text::Find(found->second);
        Line("[mods] command chart 0x%02X %s: %s\n", chart,
             "name " + std::to_string(index) + " from lang/ \"" + (info ? info->text : std::string()) + "\" (text picture " +
                 Hex(found->second) + ", record " + Hex(record) + ")");
    }
    return record;
}

void LoadInitEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_CommandListLoad__Init);
    const uint32_t id = cpu->gpr[3];
    const int32_t group = static_cast<int16_t>(cpu->gpr[4]);
    g_open = Open{};
    if (g_configured.load(std::memory_order_acquire) && id >= kFirstExtended) {
        for (const Chart& chart : g_charts) {
            if (chart.id != id) continue;
            g_open.group = group;
            g_open.chart = &chart;
            char code[8];
            std::snprintf(code, sizeof(code), "x%02x", id);
            Line("[mods] command chart 0x%02X %s: %s\n", chart,
                 "loading battle/pause/cmd_" + std::string(code) + ".pac_eng into group " + Hex(static_cast<uint32_t>(group)) + "; " +
                     std::to_string(chart.pictures.size()) + " name(s) from lang/");
            break;
        }
    }
    next(cpu);
}

void DestroyEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_PauseMenu__Destroy);
    g_open = Open{};  // the group closes in the base (TexMan::Close of pause work +0xD4)
    next(cpu);
}

}  // namespace

void Attach() {
    HookHub::AttachRuntime(site::game_CommandListLoad__Init, &LoadInitEntry, "runtime:command-chart load");
    HookHub::AttachRuntime(site::game_PauseMenu__Destroy, &DestroyEntry, "runtime:command-chart close");
    texman_runtime::Add(&ChartName, "runtime:command-chart names");
}

std::vector<std::string> Configure(const std::vector<Fighter>& fighters, std::vector<ReportLine>& report) {
    std::vector<std::string> lines;
    g_charts.clear();
    g_records.clear();
    g_open = Open{};
    for (const Fighter& fighter : fighters) {
        Chart chart;
        chart.id = fighter.id;
        chart.stringId = fighter.stringId;
        const std::string name = FighterName(fighter.stringId);
        std::vector<int> drawn;
        for (const Name& entry : CollectNames(name, [&](const std::string& key) { return text::Get(fighter.mod, key); })) {
            std::string why;
            const std::optional<uint32_t> picture = text::Label(fighter.mod, entry.text, &why);
            if (!picture) {
                report.push_back({ReportLine::Level::Warning, fighter.mod,
                                  fighter.stringId + ": lang key " + entry.key + ": " + why + "; the Command Chart keeps the file's name " +
                                      std::to_string(entry.index)});
                continue;
            }
            chart.pictures[entry.index] = *picture;
            drawn.push_back(entry.index);
        }
        if (!drawn.empty()) {
            char head[96];
            std::snprintf(head, sizeof(head), "[mods] command chart 0x%02X %s: ", fighter.id, fighter.stringId.c_str());
            const std::string text = std::to_string(drawn.size()) + " name(s) from lang/ (" + IndexList(drawn) + ")" +
                                     (fighter.fileRole ? ", drawn over the command_chart file's" : ", the others from the base's file");
            lines.push_back(head + text);
            report.push_back({ReportLine::Level::Note, fighter.mod, fighter.stringId + ": Command Chart " + text});
        }
        g_charts.push_back(std::move(chart));
    }
    g_configured.store(true, std::memory_order_release);
    return lines;
}

}  // namespace mods::command_chart
