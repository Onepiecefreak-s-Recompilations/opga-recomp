// Group hud: status.icon and item_effect.icon and the reader of the runtime HUD layer (mods/points/hud.h; mod system
// phase 9 step 14, docs/mod-system-phase9.md L6).
#include "mods/points/hud.h"

#include "memory.h"
#include "mods/item_effects.h"
#include "mods/points/battle.h"
#include "mods/status_content.h"
#include "mods/status_side.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>

namespace mods::points::hud {

ProviderPoint<std::string, IconCtx, std::string> statusIcon("status.icon");
ProviderPoint<std::string, IconCtx, std::string> effectIcon("item_effect.icon");

namespace {

namespace battle = ::mods::points::battle;

constexpr uint32_t kFighterTable = 0x803F7E18;
constexpr uint32_t kCp = 0x1E8;
constexpr uint32_t kStatusSlots = 0x6C, kStatusCount = 0x13, kOrderBytes = 0x104;
constexpr uint32_t kEffectSlots = 0x1C, kEffectCount = 10;

status_hud::IconPlan g_plan;
bool g_probe = false;
bool g_fight = false;
int64_t g_fightFrames = 0;
uint32_t g_lastShown[2] = {0xFFFFFFFFu, 0xFFFFFFFFu};
std::string g_lastText[2];

std::mutex g_mutex;
std::vector<status_hud::Placed> g_icons;
int64_t g_publishedAt = 0;

int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string Hex(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof(b), "0x%X", v);
    return b;
}

void Line(const std::string& text) {
    std::fprintf(stderr, "[status-hud] %s at %lld\n", text.c_str(), static_cast<long long>(g_fightFrames));
    std::fflush(stderr);
}

std::string Utf8(const std::filesystem::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

// The picture of a status / item effect through its provider (default: the planned look.icon).
std::string Picture(bool effect, uint32_t player, uint32_t id, const std::string& stringId) {
    const auto& map = effect ? g_plan.effect : g_plan.status;
    IconCtx ctx{player, id, stringId};
    const auto base = [&map, &stringId](IconCtx&) {
        const auto it = map.find(stringId);
        return it == map.end() ? std::string() : Utf8(it->second);
    };
    return (effect ? effectIcon : statusIcon).Call(stringId, ctx, base);
}

std::string StatusName(uint32_t id) {
    const statuses::Entry* e = statuses::Live().Find(registry::Kind::Status, id);
    return e != nullptr ? e->stringId : std::string();
}
std::string EffectName(uint32_t id) {
    const statuses::Entry* e = statuses::Live().Find(registry::Kind::ItemEffect, id);
    return e != nullptr ? e->stringId : std::string();
}

// The fighter of player p when it is active with a CHARAPARAM (0 otherwise), as the status probe.
uint32_t CpOf(uint32_t p) {
    uint32_t fighter = 0;
    if (!Memory::TryRead32(kFighterTable + 4 * p, fighter) || fighter == 0 || !Memory::Contains(fighter + 0x234, 4)) return 0;
    if ((Memory::Read32(fighter + 0x38) & 5u) != 5u) return 0;
    const uint32_t cp = Memory::Read32(fighter + kCp);
    return cp != 0 && Memory::Contains(cp, 0x138) ? cp : 0;
}

// Block +0x44 of the player's HUD block (0 when there is no HUD).
uint32_t ShownWord(uint32_t p) {
    uint32_t hud = 0, shown = 0;
    if (!Memory::TryRead32(kHudPtr, hud) || hud == 0) return 0;
    if (!Memory::TryRead32(hud + kHudOffset + kBlock + kBlockStride * p + kShown, shown)) return 0;
    return shown;
}

void Collect(uint32_t p, uint32_t cp, std::vector<status_hud::Shown>& out) {
    const auto add = [&](bool effect, uint32_t id, uint32_t order, const std::string& name) {
        if (name.empty()) return;
        std::string picture = Picture(effect, p, id, name);
        if (!picture.empty()) out.push_back({p, effect, id, name, order, std::move(picture)});
    };
    for (uint32_t id = 0; id < kStatusCount; ++id) {
        if (Memory::Read16(cp + kStatusSlots + 8 * id) != 0) add(false, id, Memory::Read8(cp + kOrderBytes + id), StatusName(id));
    }
    for (const auto& [id, order] : status_side::ActiveSide(cp)) add(false, id, order, StatusName(id));
    for (uint32_t slot = 0; slot < kEffectCount; ++slot) {
        if (Memory::Read32(cp + kEffectSlots + 8 * slot) != 0) add(true, slot, 0, EffectName(slot));
    }
    if (item_effects::Active() && item_effects::BlockOf(cp) != 0) {
        for (const item_effects::Definition& d : item_effects::Definitions()) {
            if (item_effects::Value(cp, d.id) != 0) add(true, d.id, 0, d.stringId);
        }
    }
}

std::string PlacedText(const status_hud::Placed& placed) {
    char where[96];
    std::snprintf(where, sizeof(where), "at (%.3f, %.3f) size %.3f", placed.x, placed.y, placed.size);
    const status_hud::Shown& s = placed.icon;
    std::string picture = s.picture;
    // The probe names the picture from the mod's folder on ("icons/drop.png") when it is a content icon.
    for (const auto* map : {&g_plan.status, &g_plan.effect}) {
        const auto it = map->find(s.stringId);
        if (it != map->end() && Utf8(it->second) == s.picture) {
            const std::filesystem::path full = it->second;
            const std::u8string shortName = (full.parent_path().filename() / full.filename()).generic_u8string();
            picture.assign(shortName.begin(), shortName.end());
        }
    }
    return std::string("P") + std::to_string(s.player + 1) + " " + s.stringId + " (" + Hex(s.id) + ")" +
           (s.effect ? std::string() : " order " + std::to_string(s.order)) + " " + where + " picture " + picture;
}

void Publish(std::vector<status_hud::Placed> icons) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_icons = std::move(icons);
    g_publishedAt = NowMs();
}

void OnTick(battle::Tick&) {
    // Providers are fixed at the freeze and the plan before the first tick: decided once.
    static const bool any = !g_plan.Empty() || !statusIcon.Keys().empty() || !effectIcon.Keys().empty();
    if (!any) return;
    uint32_t params = 0, flags = 0;
    const bool running = Memory::TryRead32(battle::kBattleParamPtr, params) && params != 0 &&
                         Memory::TryRead32(params + 0x180, flags) && (flags & 1u) != 0;
    if (running) g_fight = true;
    if (running) ++g_fightFrames;
    std::vector<status_hud::Shown> shown;
    bool window[2] = {false, false};
    for (uint32_t p = 0; p < 2; ++p) {
        const uint32_t word = ShownWord(p);
        if (g_probe && g_fight && word != g_lastShown[p]) {
            if (g_lastShown[p] != 0xFFFFFFFFu) Line("shown: P" + std::to_string(p + 1) + " " + std::to_string(g_lastShown[p]) + " -> " + std::to_string(word));
            g_lastShown[p] = word;
        }
        window[p] = running && word != 0;
        const uint32_t cp = CpOf(p);
        if (window[p] && cp != 0) Collect(p, cp, shown);
    }
    std::vector<status_hud::Placed> placed = status_hud::Layout(std::move(shown));
    if (g_probe && g_fight) {
        for (uint32_t p = 0; p < 2; ++p) {
            std::vector<std::string> lines;
            for (const status_hud::Placed& icon : placed) if (icon.icon.player == p) lines.push_back(PlacedText(icon));
            std::string text;
            for (const std::string& l : lines) text += l + "\n";
            if (text == g_lastText[p]) continue;
            g_lastText[p] = text;
            if (lines.empty()) Line("icons: P" + std::to_string(p + 1) + " none");
            for (const std::string& l : lines) Line("icon: " + l);
        }
    }
    Publish(std::move(placed));
}

}  // namespace

void Attach() {
    const char* probe = std::getenv("OPGA_TEST_HUD_PROBE");
    g_probe = probe != nullptr && *probe != '\0' && *probe != '0';
    const OwnerId owner = HookHub::RegisterOwner("runtime:status-hud", Tier::Runtime);
    battle::tick.Subscribe(owner, &OnTick);
    if (g_probe) std::fprintf(stderr, "[status-hud] armed: OPGA_TEST_HUD_PROBE=%s\n", probe);
}

void Configure(status_hud::IconPlan plan) { g_plan = std::move(plan); }

Frame Current() {
    std::lock_guard<std::mutex> lock(g_mutex);
    Frame frame;
    frame.fresh = g_publishedAt != 0 && NowMs() - g_publishedAt <= 200;
    if (frame.fresh) frame.icons = g_icons;
    return frame;
}

}  // namespace mods::points::hud
