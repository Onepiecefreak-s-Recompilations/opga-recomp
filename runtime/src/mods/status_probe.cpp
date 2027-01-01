// Status probe (mods/status_probe.h; docs/test-entry.md, docs/mod-system-phase9.md step 1): the status slots, order bytes,
// item-effect slots, mirror words and HP of the two fighters, as change lines from the fight anchor. Tests only: without
// OPGA_TEST_STATUS_PROBE Arm subscribes nothing.
//
// Game facts (Ghidra opga, read-only; vault entities/status-effects "Storage", "Status slots in code for mod status
// effects"):
// - CHARAPARAM (0x138 bytes, fighter +0x1E8): status slot id at +0x6C + 8 id {s16 active, s16 duration (CharaStatus::Set
//   800921F0 stores r5 as a halfword at +0x6E), s16 elapsed}, ids 0-0x12; order bytes +0x104 + id; item-effect slot s at
//   +0x1C + 8 s {u32 active, s16 frames left (+0x20)}, s 0-9; +0x120 max HP, +0x122 HP taken (s16).
// - The fighter's mirror words +0x228 / +0x22C / +0x230, rewritten each frame by CharaStateFx::Update 80082BE4.
#include "mods/status_probe.h"

#include "memory.h"
#include "mods/hook_hub.h"
#include "mods/points/battle.h"
#include "mods/points/fighter_param.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#include <vector>

namespace mods::status_probe {

namespace {

namespace battle = ::mods::points::battle;

constexpr uint32_t kFighterTable = 0x803F7E18;
constexpr uint32_t kCp = 0x1E8;
constexpr uint32_t kStatus = 0x6C, kStatusCount = 0x13;
constexpr uint32_t kOrder = 0x104;
constexpr uint32_t kEffects = 0x1C, kEffectCount = 10;
constexpr uint32_t kMaxHp = 0x120, kTaken = 0x122;
constexpr uint32_t kMirrors[3] = {0x228, 0x22C, 0x230};

struct Slot {
    int16_t active = 0, duration = 0, elapsed = 0;
};
struct Effect {
    uint32_t active = 0;
    int16_t left = 0;
};
struct State {
    bool known = false;
    bool announced = false;  // the fighter line since the anchor
    uint32_t fighter = 0, cp = 0;
    std::array<Slot, kStatusCount> status{};
    std::array<uint8_t, kStatusCount> order{};
    std::array<Effect, kEffectCount> effects{};
    std::array<uint32_t, 3> mirror{};
    int16_t taken = 0, maxHp = 0;
};

bool g_armed = false;
std::set<int64_t> g_snapshots;
bool g_fight = false;
int64_t g_fightFrames = 0;
State g_state[2];
std::vector<Extra> g_extras;

void Line(const std::string& text) {
    std::fprintf(stderr, "[status-probe] %s\n", text.c_str());
    std::fflush(stderr);
}

std::string Hex(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof(b), "0x%X", v);
    return b;
}

std::string At() { return g_fight ? " at " + std::to_string(g_fightFrames) : std::string(" at setup"); }

State Read(uint32_t fighter, uint32_t cp) {
    State s;
    s.known = true;
    s.fighter = fighter;
    s.cp = cp;
    for (uint32_t i = 0; i < kStatusCount; ++i) {
        const uint32_t at = cp + kStatus + 8 * i;
        s.status[i] = {static_cast<int16_t>(Memory::Read16(at)), static_cast<int16_t>(Memory::Read16(at + 2)),
                       static_cast<int16_t>(Memory::Read16(at + 4))};
        s.order[i] = Memory::Read8(cp + kOrder + i);
    }
    for (uint32_t i = 0; i < kEffectCount; ++i) {
        const uint32_t at = cp + kEffects + 8 * i;
        s.effects[i] = {Memory::Read32(at), static_cast<int16_t>(Memory::Read16(at + 4))};
    }
    for (uint32_t i = 0; i < 3; ++i) s.mirror[i] = Memory::Read32(fighter + kMirrors[i]);
    s.taken = static_cast<int16_t>(Memory::Read16(cp + kTaken));
    s.maxHp = static_cast<int16_t>(Memory::Read16(cp + kMaxHp));
    return s;
}

std::string OrderText(const State& s) {
    std::string text;
    for (uint32_t i = 0; i < kStatusCount; ++i) {
        if (s.order[i] != 0) text += (text.empty() ? "" : " ") + Hex(i).substr(2) + ":" + std::to_string(s.order[i]);
    }
    return text.empty() ? "-" : text;
}

// The fighter of player p when it is active with a CHARAPARAM (0s otherwise).
Fighter Current(uint32_t p) {
    Fighter f{p, 0, 0};
    uint32_t fighter = 0;
    if (!Memory::TryRead32(kFighterTable + 4 * p, fighter) || fighter == 0 || !Memory::Contains(fighter + 0x234, 4)) return f;
    if ((Memory::Read32(fighter + 0x38) & 5u) != 5u) return f;
    const uint32_t cp = Memory::Read32(fighter + kCp);
    if (cp == 0 || !Memory::Contains(cp, 0x138)) return f;
    f.fighter = fighter;
    f.cp = cp;
    return f;
}

void Compare(const Fighter& f) {
    State& old = g_state[f.player];
    const State now = Read(f.fighter, f.cp);
    const std::string who = "P" + std::to_string(f.player + 1);
    if (!old.known || !old.announced || old.cp != f.cp || old.fighter != f.fighter) {
        const bool fresh = !old.known || old.cp != f.cp || old.fighter != f.fighter;
        Line("fighter: " + who + " " + Hex(f.fighter) + " cp " + Hex(f.cp) + " hp " + std::to_string(now.taken) + "/" +
             std::to_string(now.maxHp) + At());
        if (fresh) {
            old = now;
            old.announced = true;
            for (const Extra& e : g_extras) if (e.reset) e.reset(f);
            return;
        }
        old.announced = true;
    }
    for (uint32_t i = 0; i < kStatusCount; ++i) {
        const Slot& a = old.status[i];
        const Slot& b = now.status[i];
        const std::string id = Hex(i).substr(2);
        if (a.active == 0 && b.active != 0) {
            Line("status: " + who + " set " + id + " dur " + std::to_string(b.duration) + " order " +
                 std::to_string(now.order[i]) + (b.elapsed != 0 ? " elapsed " + std::to_string(b.elapsed) : "") + At());
        } else if (a.active != 0 && b.active == 0) {
            Line("status: " + who + " end " + id + " dur " + std::to_string(a.duration) + " elapsed " +
                 std::to_string(a.elapsed) + At());
        } else if (b.active != 0 && b.elapsed < a.elapsed) {
            Line("status: " + who + " set " + id + " dur " + std::to_string(b.duration) + " order " +
                 std::to_string(now.order[i]) + " (again, elapsed " + std::to_string(a.elapsed) + " -> " +
                 std::to_string(b.elapsed) + ")" + At());
        } else if (b.active != 0 && b.duration != a.duration) {
            Line("status: " + who + " dur " + id + " " + std::to_string(a.duration) + " -> " + std::to_string(b.duration) + At());
        }
    }
    if (old.order != now.order) Line("order: " + who + " " + OrderText(now) + At());
    for (uint32_t i = 0; i < kEffectCount; ++i) {
        const Effect& a = old.effects[i];
        const Effect& b = now.effects[i];
        const std::string value = b.active != 1 ? " value " + Hex(b.active) : "";
        if (a.active == 0 && b.active != 0) {
            Line("effect: " + who + " slot " + std::to_string(i) + " on " + std::to_string(b.left) + value + At());
        } else if (a.active != 0 && b.active == 0) {
            Line("effect: " + who + " slot " + std::to_string(i) + " off" + At());
        } else if (b.active != 0 && (b.left > a.left || b.active != a.active)) {
            Line("effect: " + who + " slot " + std::to_string(i) + " on " + std::to_string(b.left) + value + " (again)" + At());
        }
    }
    for (uint32_t i = 0; i < 3; ++i) {
        if (old.mirror[i] != now.mirror[i]) {
            Line("mirror: " + who + " +" + Hex(kMirrors[i]) + " " + Hex(old.mirror[i]) + " -> " + Hex(now.mirror[i]) + At());
        }
    }
    if (old.taken != now.taken) {
        Line("hp: " + who + " taken " + std::to_string(old.taken) + " -> " + std::to_string(now.taken) + At());
    }
    std::vector<std::string> lines;
    for (const Extra& e : g_extras) if (e.changes) e.changes(f, lines);
    for (const std::string& l : lines) Line(l + At());
    old = now;
    old.announced = true;
}

void Snapshot(const Fighter& f) {
    const State s = Read(f.fighter, f.cp);
    std::string status, effects;
    for (uint32_t i = 0; i < kStatusCount; ++i) {
        const Slot& slot = s.status[i];
        if (slot.active == 0) continue;
        status += (status.empty() ? "" : ", ") + Hex(i).substr(2) + " dur " + std::to_string(slot.duration) + " elapsed " +
                  std::to_string(slot.elapsed) + " order " + std::to_string(s.order[i]);
    }
    for (uint32_t i = 0; i < kEffectCount; ++i) {
        if (s.effects[i].active == 0) continue;
        effects += (effects.empty() ? "" : ", ") + std::to_string(i) + " left " + std::to_string(s.effects[i].left);
    }
    std::string text = "snapshot at " + std::to_string(g_fightFrames) + ": P" + std::to_string(f.player + 1) + " hp " +
                       std::to_string(s.taken) + "/" + std::to_string(s.maxHp) + "; status " + (status.empty() ? "-" : status) +
                       "; effects " + (effects.empty() ? "-" : effects) + "; mirror " + Hex(s.mirror[0]) + " " +
                       Hex(s.mirror[1]) + " " + Hex(s.mirror[2]) + "; order " + OrderText(s);
    for (const Extra& e : g_extras) {
        if (e.snapshot) {
            const std::string more = e.snapshot(f);
            if (!more.empty()) text += "; " + more;
        }
    }
    Line(text);
}

void OnTick(battle::Tick&) {
    uint32_t params = 0, flags = 0;
    const bool running = Memory::TryRead32(battle::kBattleParamPtr, params) && params != 0 &&
                         Memory::TryRead32(params + 0x180, flags) && (flags & 1u) != 0;
    if (!g_fight) {
        if (!running) return;
        g_fight = true;
        Line("anchor: the round is running");
    }
    if (running) ++g_fightFrames;
    for (uint32_t p = 0; p < 2; ++p) {
        const Fighter f = Current(p);
        if (f.cp == 0) continue;
        Compare(f);
        if (running && g_snapshots.count(g_fightFrames) != 0) Snapshot(f);
    }
}

void OnReset(::mods::points::fighter::ParamReset& r) {
    const uint32_t p = r.player;
    Line(std::string("reset: P") + std::to_string(p + 1) + (r.create ? " create" : " reset") + " cp " + Hex(r.cp) + At());
    if (p >= 2 || r.fighter == 0) return;
    g_state[p] = Read(r.fighter, r.cp);
    Fighter f{p, r.fighter, r.cp};
    for (const Extra& e : g_extras) if (e.reset) e.reset(f);
}

}  // namespace

bool Armed() { return g_armed; }

void AddExtra(Extra extra) { g_extras.push_back(std::move(extra)); }

void Arm() {
    const char* probe = std::getenv("OPGA_TEST_STATUS_PROBE");
    if (probe == nullptr || *probe == '\0') return;
    const std::string text = probe;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t end = text.find(',', pos);
        if (end == std::string::npos) end = text.size();
        const std::string item = text.substr(pos, end - pos);
        if (!item.empty()) g_snapshots.insert(std::strtoll(item.c_str(), nullptr, 0));
        pos = end + 1;
    }
    g_armed = true;
    const OwnerId owner = HookHub::RegisterOwner("runtime:status-probe", Tier::Runtime);
    battle::tick.Subscribe(owner, &OnTick);
    ::mods::points::fighter::paramReset.Subscribe(owner, &OnReset);
    Line("armed: OPGA_TEST_STATUS_PROBE=" + text);
}

}  // namespace mods::status_probe
