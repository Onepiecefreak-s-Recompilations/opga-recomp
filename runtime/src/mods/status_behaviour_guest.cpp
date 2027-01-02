// The game side of the status behaviour (mods/status_behaviour.h; docs/mod-system-phase9.md step 10): the
// GetMoveSpeedRate wrap (status.speed), the RemapInput adapter (status.input), the ResolveHitResult runtime handler
// (status.contact; phase 9 step 11 runs item_effect.guard_break inside it), and the status.fx_before / fx_after
// subscribers (the input and ai mirror bits, the rotation angle and button table, water, the cleanse), with their lines
// on the status probe (OPGA_TEST_STATUS_PROBE).
//
// Game facts (Ghidra opga, read-only, 2027-01-02; vault entities/status-effects):
// - GetMoveSpeedRate 8002FE40(fighter) -> f1, callers RunMain 80030128 and AirMoveMain 8002FAA0: 1.0 x the facing
//   factor (0.95 / 0.9 past 1.178 / 1.96 rad) x the distance factor (0.9 within 2.0, a ramp to 1.0 at 5.0), both only
//   when BattleParam::GetFighterCount 800599A0 answers 2 and both towards the other slot's fighter, x 1.5 for
//   item-effect slot 2 or 8 or CHARAPARAM +0x130 >= 3, x 0.8 for slot 1 or status 5 or 6, x fighter +0x64C4 x +0x1FD0,
//   clamped to 0.75-1.5 (0x803F93F0 / 0x803F9460).
// - RemapInput 80034844(fighter, float* x, float* z, u32* buttons): nothing when fighter +0x24 & 1; +0x228 & 0x84: the
//   stick (x, 0, z) turned by RotY(+0x6060); +0x228 & 0x80: buttons 0x40000 / 0x20000 / 0x8000 / 0x10000 replaced by
//   +0x6064 / +0x6068 / +0x606C / +0x6070. Its only writers of +0x6060-+0x6070 are in CharaStateFx::Update (status 2
//   8008398C, 0xE 80083A98 / 80083ABC-80083B84, 7 80084090), on the frame the status's particle is created, with
//   rand 80226D54 (& 0x7FFF) % 3. +0x228 bits 4 / 0x80 are set and cleared one by one (80085398 / 800853BC,
//   80083BB0 / 80083BEC), with no end path.
// - ResolveHitResult 800543A0(defender hit object, info): info +0 the attack record (word 0 the class), +4 the hitter's
//   hit object; the result is stored at defender +0x80 (stw 80054814); results 0, 1, 5, 6 reach the burning tail
//   80054994 (hitter +0x3C & 0x2000000 and class 9 / 10: defender +0x44 |= 0x20000000, hitter +0x44 |= 0x40000000),
//   results 2 and 3 only from hitter types (+8) 6-8 with +0x34 & 0x800000 clear (80054574, 80054918).
//   A fighter's hit object is fighter +0x1F0 (hit object +8 == 1).
// - UpdatePreAction's water test: Stage::HasWater 8005FE34() (r3, the bool height != -10000.0), Stage::GetWaterHeight
//   8005FE00() (f1; the height is StageTable::GetFloat08 8012999C, r13-0x77F0 only a null check), Hit::GetPosition
//   8006C6C8(fighter +0x280) +4 the y, y <= height clears status 0 (80035094).
// - CharaStateFx::Update, a per-frame if: on a frame fighter +0x64D8 (s16) != 0 (80082E28) it clears 1, 6, 2, 0xE, 0xF,
//   0x10 (80082FF4-80083030) and then counts it down by 1 only while it is above 0 (ble 8008303C).
#include "mods/status_behaviour.h"

#include "guest_abi/cpu_context.h"
#include "hle/opga/guest_call.h"
#include "memory.h"
#include "mods/hook_hub.h"
#include "mods/item_effects.h"
#include "mods/points/status.h"
#include "mods/sites.h"
#include "mods/status_content.h"
#include "mods/status_probe.h"
#include "mods/status_side.h"

#include <cstdio>
#include <deque>
#include <map>
#include <set>
#include <string>

OPGA_SITE(game_CharaAction__GetMoveSpeedRate)   // 8002FE40
OPGA_SITE(game_CharaAction__RemapInput)         // 80034844
OPGA_SITE(game_HitContMan__ResolveHitResult)    // 800543A0

namespace mods::status_behaviour {

namespace {

namespace sp = ::mods::points::status;

constexpr uint32_t kStatusSet = 0x800921F0u, kStatusClear = 0x800921D4u;
constexpr uint32_t kHasWater = 0x8005FE34u, kGetWaterHeight = 0x8005FE00u, kHitGetPosition = 0x8006C6C8u;
constexpr uint32_t kFighterCp = 0x1E8, kFighterHit = 0x1F0, kFighterPosHit = 0x280, kFighterFlags24 = 0x24;
constexpr uint32_t kCpPlayer = 0x132;

class GameMemory final : public tables::GuestMemory {
public:
    bool Read(uint32_t address, uint8_t* out, size_t size) const override {
        if (!Memory::Contains(address, size)) return false;
        for (size_t i = 0; i < size; ++i) out[i] = Memory::Read8(address + static_cast<uint32_t>(i));
        return true;
    }
    bool Write(uint32_t address, const uint8_t* in, size_t size) override {
        if (!Memory::Contains(address, size)) return false;
        for (size_t i = 0; i < size; ++i) Memory::Write8(address + static_cast<uint32_t>(i), in[i]);
        return true;
    }
};

GameMemory g_memory;
Rules g_rules;
std::vector<uint32_t> g_cleanse;             // the default cleanse list (the game's six, then cleansed = true)
bool g_listenFx = false;                     // the fx subscribers act (a rule with bits, water, cleansed, or a point)
HitAround g_hitAround = nullptr;
std::map<uint32_t, Added> g_added;           // fighter -> the mirror bits added after the last CharaStateFx::Update
std::map<uint32_t, std::set<uint32_t>> g_on; // fighter -> the rotate / shuffle statuses on last frame
uint32_t g_angleTurn = 0;                    // the runtime's rotation counter (AngleOf)
uint32_t g_shuffleTurn = 0;
std::map<uint32_t, float> g_lastRate;        // the status probe's view: player -> last final rate
std::map<uint32_t, std::deque<std::string>> g_events;  // player -> probe lines since its tick
// The AI lines of the status probe: from the first frame a status with +0x228 / +0x22C bits is on for a fighter, its AI
// block (*(fighter +0x1D8), AiStatus::Update 800073B4) +0xF0 and the mash flag +0x140 as they change.
std::map<uint32_t, std::pair<uint32_t, uint32_t>> g_aiSeen;  // fighter -> (+0xF0, +0x140)
std::set<uint32_t> g_aiWatch;

std::string Hex(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof(b), "0x%X", v);
    return b;
}

void Event(uint32_t player, const std::string& text) {
    if (status_probe::Armed()) g_events[player].push_back(text);
}

bool ValidCp(uint32_t cp) { return cp != 0 && Memory::Contains(cp, 0x138); }

uint32_t PlayerOf(uint32_t cp) { return ValidCp(cp) ? Memory::Read16(cp + kCpPlayer) : 0; }

// A status is on: vanilla through the game's GetActive (a guest call would go through the status wraps; the slot is read
// directly instead, as status_side::Read does), an added one from its side slot.
bool StatusOn(uint32_t cp, uint32_t id) {
    const std::optional<status_side::Slot> slot = status_side::Read(cp, id);
    return slot && slot->active != 0;
}

bool EffectOn(uint32_t cp, uint32_t id) { return item_effects::Active() && item_effects::Value(cp, id) != 0; }

// ---- status.speed ----

void SpeedEntry(CpuContext* cpu) {
    const uint32_t fighter = cpu->gpr[3];
    HookHub::Next(site::game_CharaAction__GetMoveSpeedRate)(cpu);
    if ((!g_rules.AnySpeed() && !sp::speed.HasSubscribers()) || !Memory::Contains(fighter + kFighterCp, 4)) return;
    const uint32_t cp = Memory::Read32(fighter + kFighterCp);
    if (!ValidCp(cp)) return;
    const float vanilla = static_cast<float>(cpu->fpr[1].d);
    const double factor = SpeedFactor(g_rules, [cp](uint32_t id) { return StatusOn(cp, id); },
                                      [cp](uint32_t id) { return EffectOn(cp, id); });
    float rate = static_cast<float>(vanilla * factor);
    sp::Speed ctx{fighter, PlayerOf(cp), vanilla, static_cast<float>(factor)};
    if (sp::speed.HasSubscribers()) rate = sp::speed.Apply(ctx, rate);
    if (rate != vanilla) cpu->fpr[1].d = rate;
    if (status_probe::Armed()) {
        auto it = g_lastRate.find(ctx.player);
        const bool changed = rate != vanilla;
        if (changed && (it == g_lastRate.end() || it->second != rate / vanilla)) {
            char text[160];
            std::snprintf(text, sizeof(text), "speed: P%u rate %.4f -> %.4f (factor %.4f)", ctx.player + 1, vanilla, rate, factor);
            Event(ctx.player, text);
            g_lastRate[ctx.player] = rate / vanilla;
        } else if (!changed && it != g_lastRate.end()) {
            Event(ctx.player, "speed: P" + std::to_string(ctx.player + 1) + " rate vanilla again");
            g_lastRate.erase(it);
        }
    }
}

// ---- status.input (adapter: linked only with a subscriber) ----

void RemapInputAdapter(CpuContext* cpu) {
    const uint32_t fighter = cpu->gpr[3], px = cpu->gpr[4], pz = cpu->gpr[5], pb = cpu->gpr[6];
    if (!Memory::Contains(px, 4) || !Memory::Contains(pz, 4) || !Memory::Contains(pb, 4) || !Memory::Contains(fighter + 0x230, 4)) {
        return Sites::Base(site::game_CharaAction__RemapInput)(cpu);
    }
    const uint32_t mirror = Memory::Read32(fighter + kMirror228);
    const bool skip = (Memory::Read32(fighter + kFighterFlags24) & 1u) != 0;
    const uint32_t cp = Memory::Read32(fighter + kFighterCp);
    sp::Input ctx{cpu, fighter, PlayerOf(cp), Memory::ReadFloat32(px), Memory::ReadFloat32(pz), Memory::Read32(pb),
                  !skip && (mirror & kRotateBits) != 0, !skip && (mirror & kShuffleBit) != 0};
    sp::input.Run(ctx, [&](sp::Input& c) {
        Memory::WriteFloat32(px, c.x);
        Memory::WriteFloat32(pz, c.z);
        Memory::Write32(pb, c.buttons);
        Sites::Base(site::game_CharaAction__RemapInput)(cpu);
        c.x = Memory::ReadFloat32(px);
        c.z = Memory::ReadFloat32(pz);
        c.buttons = Memory::Read32(pb);
    });
    Memory::WriteFloat32(px, ctx.x);
    Memory::WriteFloat32(pz, ctx.z);
    Memory::Write32(pb, ctx.buttons);
}

// ---- status.contact (and step 11's guard break around the game's body) ----

uint32_t FighterOfHit(uint32_t hit) {
    if (hit == 0 || !Memory::Contains(hit, 0x90) || Memory::Read32(hit + 8) != 1) return 0;
    return hit - kFighterHit;
}

void BaseOfHit(CpuContext* cpu) { HookHub::Next(site::game_HitContMan__ResolveHitResult)(cpu); }

void ResolveHitEntry(CpuContext* cpu) {
    const uint32_t defenderHit = cpu->gpr[3], info = cpu->gpr[4];
    const CpuContext entry = *cpu;
    if (g_hitAround != nullptr) g_hitAround(cpu, &BaseOfHit);
    else BaseOfHit(cpu);
    bool contact = false;
    for (const Rule& r : g_rules.statuses) contact = contact || r.contact;
    if ((!contact && !sp::contact.HasSubscribers()) || !Memory::Contains(info, 8)) return;
    const uint32_t attack = Memory::Read32(info), hitterHit = Memory::Read32(info + 4);
    const uint32_t defender = FighterOfHit(defenderHit), attacker = FighterOfHit(hitterHit);
    if (defender == 0 || attacker == 0 || !Memory::Contains(attack, 4)) return;
    const uint32_t dcp = Memory::Read32(defender + kFighterCp), acp = Memory::Read32(attacker + kFighterCp);
    if (!ValidCp(dcp) || !ValidCp(acp)) return;
    const uint32_t result = Memory::Read32(defenderHit + 0x80), attackClass = Memory::Read32(attack);
    for (const Rule& r : g_rules.statuses) {
        if (!r.contact || !StatusOn(acp, r.id)) continue;
        sp::Contact ctx{PlayerOf(acp), PlayerOf(dcp), r.id, r.stringId, attackClass, result, ContactPasses(result, attackClass)};
        sp::contact.Run(ctx, [&](sp::Contact& c) {
            if (!c.pass) return;
            const statuses::Entry* e = statuses::Live().Find(registry::Kind::Status, r.id);
            const int16_t frames = static_cast<int16_t>(e && e->duration ? *e->duration : 0);
            OpgaGuest::Call(entry, kStatusSet, {dcp, r.id, static_cast<uint32_t>(static_cast<uint16_t>(frames))});
            OpgaGuest::Call(entry, kStatusClear, {acp, r.id});
            Event(c.attacker, "contact: P" + std::to_string(c.attacker + 1) + " passed " + r.stringId + " to P" +
                                  std::to_string(c.defender + 1) + " (class " + Hex(attackClass) + " result " + std::to_string(result) + ")");
        });
    }
}

// ---- status.fx_before / fx_after ----

float GuestFloatCall(const CpuContext& caller, uint32_t address, std::initializer_list<uint32_t> args) {
    CpuContext c = OpgaGuest::MakeCallContext(caller);
    uint32_t r = 3;
    for (uint32_t a : args) c.gpr[r++] = a;
    {
        CpuContextScope scope(&c);
        InvokeIndirectCpu(address, &c);
    }
    return static_cast<float>(c.fpr[1].d);
}

void OnFxBefore(item_effects::FxAfter& f) {
    const auto it = g_added.find(f.fighter);
    if (it == g_added.end()) return;
    MirrorBefore(g_memory, f.fighter, it->second);
    g_added.erase(it);
}

bool VanillaRotating(uint32_t cp) {
    for (const uint32_t id : kRotatingVanilla) {
        if (static_cast<int16_t>(Memory::Read16(cp + status_side::kSlots + 8 * id)) != 0) return true;
    }
    return false;
}

void OnFxAfter(item_effects::FxAfter& f) {
    if (!ValidCp(f.cp)) return;
    const uint32_t player = PlayerOf(f.cp);
    const std::string who = "P" + std::to_string(player + 1);
    // The cleanse: the list of status.cleanse while the counter ran when the game's code began.
    if (f.cleanseBefore != 0 && (g_cleanse.size() > std::size(kCleansedVanilla) || sp::cleanse.HasSubscribers())) {
        std::vector<ListPoint<sp::Cleanse, uint32_t>::Item> list;
        for (const uint32_t id : g_cleanse) list.push_back({sp::StringIdOf(id), id});
        sp::Cleanse ctx{player, f.cleanseBefore};
        if (sp::cleanse.HasSubscribers()) sp::cleanse.Apply(ctx, list);
        for (const auto& item : list) {
            if (!StatusOn(f.cp, item.entry)) continue;
            OpgaGuest::Call(*f.cpu, kStatusClear, {f.cp, item.entry});
            Event(player, "cleanse: " + who + " cleared " + item.id + " (counter " + std::to_string(f.cleanseBefore) + ")");
        }
    }
    // Water.
    bool anyWater = false;
    for (const Rule& r : g_rules.statuses) anyWater = anyWater || (r.water && StatusOn(f.cp, r.id));
    if (anyWater) {
        const bool hasWater = OpgaGuest::Call(*f.cpu, kHasWater) != 0;
        const float level = GuestFloatCall(*f.cpu, kGetWaterHeight, {});
        const uint32_t pos = OpgaGuest::Call(*f.cpu, kHitGetPosition, {f.fighter + kFighterPosHit});
        const float y = Memory::Contains(pos + 4, 4) ? Memory::ReadFloat32(pos + 4) : 0.0f;
        for (const Rule& r : g_rules.statuses) {
            if (!r.water || !StatusOn(f.cp, r.id)) continue;
            sp::Environment ctx{player, r.id, r.stringId, "water", y, level, hasWater};
            bool ends = EndsInWater(hasWater, y, level);
            if (sp::environment.HasSubscribers()) ends = sp::environment.Apply(ctx, ends);
            if (!ends) continue;
            OpgaGuest::Call(*f.cpu, kStatusClear, {f.cp, r.id});
            char text[160];
            std::snprintf(text, sizeof(text), "water: %s ended %s (y %.3f, water %.3f)", who.c_str(), r.stringId.c_str(), y, level);
            Event(player, text);
        }
    }
    // Input and ai mirror bits; the angle / table on the first frame a rotate / shuffle status is on.
    uint32_t bits228 = 0, bits22c = 0;
    std::set<uint32_t> on;
    for (const Rule& r : g_rules.statuses) {
        if ((r.Bits228() == 0 && r.ai22c == 0) || !StatusOn(f.cp, r.id)) continue;
        bits228 |= r.Bits228();
        bits22c |= r.ai22c;
        if (r.rotate || r.shuffle) on.insert(r.id);
    }
    std::set<uint32_t>& before = g_on[f.fighter];
    for (const uint32_t id : on) {
        if (before.count(id) != 0) continue;
        const Rule* r = g_rules.Status(id);
        if (r->rotate && !VanillaRotating(f.cp)) {
            const float angle = AngleOf(g_angleTurn++);
            Memory::WriteFloat32(f.fighter + kAngle, angle);
            char text[128];
            std::snprintf(text, sizeof(text), "input: %s %s rotates the stick by %.4f", who.c_str(), r->stringId.c_str(), angle);
            Event(player, text);
        }
        if (r->shuffle && static_cast<int16_t>(Memory::Read16(f.cp + status_side::kSlots + 8 * 0xE)) == 0) {
            std::vector<uint32_t> picks;
            for (int i = 0; i < 16; ++i) picks.push_back((g_shuffleTurn * 7u + static_cast<uint32_t>(i) * 5u + 1u) % 4u);
            ++g_shuffleTurn;
            const std::vector<uint32_t> table = ShuffleButtons(picks);
            std::string text = "input: " + who + " " + r->stringId + " shuffles the buttons:";
            for (size_t i = 0; i < table.size(); ++i) {
                Memory::Write32(f.fighter + kButtonTable + 4 * static_cast<uint32_t>(i), table[i]);
                text += " " + Hex(table[i]);
            }
            Event(player, text);
        }
    }
    before = on;
    if ((bits228 != 0 || bits22c != 0) && status_probe::Armed()) g_aiWatch.insert(f.fighter);
    if (bits228 != 0 || bits22c != 0) g_added[f.fighter] = MirrorAfter(g_memory, f.fighter, bits228, bits22c);
}

// ---- the status probe's lines ----

void ProbeChanges(const status_probe::Fighter& f, std::vector<std::string>& lines) {
    auto it = g_events.find(f.player);
    if (it != g_events.end()) {
        for (const std::string& line : it->second) lines.push_back(line);
        it->second.clear();
    }
    if (g_aiWatch.count(f.fighter) == 0 || !Memory::Contains(f.fighter + 0x1D8, 4)) return;
    const uint32_t ai = Memory::Read32(f.fighter + 0x1D8);
    if (ai == 0 || !Memory::Contains(ai + 0x140, 4)) return;
    const std::pair<uint32_t, uint32_t> now{Memory::Read32(ai + 0xF0), Memory::Read32(ai + 0x140)};
    const auto seen = g_aiSeen.find(f.fighter);
    if (seen != g_aiSeen.end() && seen->second == now) return;
    g_aiSeen[f.fighter] = now;
    lines.push_back("ai: P" + std::to_string(f.player + 1) + " +0xF0 " + Hex(now.first) + " +0x140 " + std::to_string(now.second));
}
void ProbeReset(const status_probe::Fighter&) {}
std::string ProbeSnapshot(const status_probe::Fighter&) { return std::string(); }

}  // namespace

void SetHitAround(HitAround around) { g_hitAround = around; }

void Attach() {
    const OwnerId owner = HookHub::RegisterOwner(kOwner, Tier::Runtime);
    HookHub::AttachRuntime(site::game_CharaAction__GetMoveSpeedRate, &SpeedEntry, "runtime:status-behaviour speed");
    HookHub::AttachRuntime(site::game_HitContMan__ResolveHitResult, &ResolveHitEntry, "runtime:status-behaviour contact");
    HookHub::BindSite(site::game_CharaAction__RemapInput, &RemapInputAdapter, "status.input@80034844", {&sp::input});
    item_effects::fxBefore.Subscribe(owner, [](item_effects::FxAfter& f) {
        if (g_listenFx) OnFxBefore(f);
    });
    item_effects::fxAfter.Subscribe(owner, [](item_effects::FxAfter& f) {
        if (g_listenFx) OnFxAfter(f);
    });
    status_probe::AddExtra({&ProbeChanges, &ProbeReset, &ProbeSnapshot});
}

void Plan(const statuses::Plan& plan) {
    g_rules = FromPlan(plan);
    g_cleanse = CleanseIds(g_rules);
    g_added.clear();
    g_on.clear();
    g_listenFx = g_rules.live || sp::cleanse.HasSubscribers() || sp::environment.HasSubscribers();
    if (!g_rules.live) return;
    std::string text;
    for (const Rule& r : g_rules.statuses) {
        std::string what;
        if (r.speed != 1.0) {
            char s[32];
            std::snprintf(s, sizeof(s), " speed %g", r.speed);
            what += s;
        }
        if (r.rotate) what += " rotate";
        if (r.shuffle) what += " shuffle";
        if (r.contact) what += " contact";
        if (r.cleansed) what += " cleansed";
        if (r.water) what += " water";
        if (r.ai228 != 0) what += " ai +0x228 " + Hex(r.ai228);
        if (r.ai22c != 0) what += " ai +0x22C " + Hex(r.ai22c);
        text += (text.empty() ? "" : ", ") + r.stringId + what;
    }
    for (const Rule& r : g_rules.effects) {
        char s[32];
        std::snprintf(s, sizeof(s), " speed %g", r.speed);
        text += (text.empty() ? "" : ", ") + r.stringId + s;
    }
    std::fprintf(stderr, "[mods] status behaviour: %s\n", text.c_str());
    std::fflush(stderr);
}

const Rules& LiveRules() { return g_rules; }

}  // namespace mods::status_behaviour
