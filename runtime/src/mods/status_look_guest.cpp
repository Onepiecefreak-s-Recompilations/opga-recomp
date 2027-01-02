// The game side of the look of statuses and item effects (runtime/include/mods/status_look.h; docs/mod-system-phase9.md
// step 13): the UpdateTint handler (status.tint), the status.fx_after subscriber (particles, models, sounds,
// status.look), the slot records in mod RAM, and the status probe's lines (OPGA_TEST_STATUS_PROBE).
#include "mods/status_look.h"

#include "guest_abi/cpu_context.h"
#include "hle/opga/guest_call.h"
#include "memory.h"
#include "mods/item_effects.h"
#include "mods/mod_ram.h"
#include "mods/points/fighter_param.h"
#include "mods/sites.h"
#include "mods/sound_service.h"
#include "mods/status_probe.h"
#include "mods/status_side.h"

#include <algorithm>
#include <cstdio>
#include <deque>
#include <map>
#include <set>

OPGA_SITE(game_CharaStateFx__UpdateTint)   // 800822DC

namespace mods::status_look {

FilterPoint<TintCtx, TintChoice> tint("status.tint");
ProviderPoint<std::string, LookCtx, statuses::Look> look("status.look");

namespace {

using registry::Kind;

// Game functions (status_look.h).
constexpr uint32_t kTestFlags = 0x80059804u;          // BattleParam::TestFlags(flags) -> bool
constexpr uint32_t kFadeFighterTint = 0x8004B9A8u;    // (player, u8 rgba[4]*, int frames)
constexpr uint32_t kCreateParticle = 0x8009E124u;     // (slot, bank, index, pos*, dir* or 0, 0) -> slot or 0
constexpr uint32_t kCreateModelDefault = 0x8009DB3Cu; // (slot, model, -1, pos*, rot*, scale*) -> slot or 0
constexpr uint32_t kSetSrt = 0x8009C4A8u;             // (slot, pos*, 0, 0)
constexpr uint32_t kSetPaused = 0x8009C620u;          // (slot, bool)
constexpr uint32_t kRelease = 0x8009C8CCu;            // (slot)
constexpr uint32_t kGetPartPosition = 0x8009440Cu;    // (fighter, part, pos*) -> bool
constexpr uint32_t kOwnBank = 0x66u, kOwnBankTable = 0x803F9F58u;  // GetPlayerEffectSlotBase 800986E4's table
constexpr uint32_t kSlotSize = 0xDC, kSlotFlags = 0xC, kInUse = 0x20000u;
constexpr uint32_t kFighterPlayer = 0x8, kFighterCp = 0x1E8;
constexpr uint32_t kCpOrder = 0x104, kEffectSlots = 0x1C;

std::string Hex(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof(b), "0x%X", v);
    return b;
}

Rules g_rules;
bool g_listen = false;                       // the fx subscriber acts (a rule) / the tint handler acts
uint32_t g_scratch = 0;                      // mod RAM: pos +0, rot +0xC, scale +0x18, rgba +0x24 (0x40 bytes)
std::set<uint32_t> g_composed;               // model numbers whose battle.pac entry the composition added
std::vector<ModelFile> g_models;
uint32_t g_turn = 0;                         // the models' rotation sequence

struct Active {
    bool on = false;
    statuses::Look look;                     // this activation's (status.look)
    uint32_t block = 0, capacity = 0;        // slot records in mod RAM
    uint32_t frames = 0;
    std::vector<uint32_t> modelParts;
    uint32_t creates = 0;
};
std::map<std::pair<uint32_t, size_t>, Active> g_active;   // (fighter, rule)

struct TintState {
    bool applied = false;
    uint8_t colour[3] = {0, 0, 0};
    std::string id;
    uint32_t frames = 0;
    uint8_t resend = 0;                      // the status mode written to +0x64DD until the game sends its own
};
std::map<uint32_t, TintState> g_tint;        // fighter
std::map<uint32_t, std::deque<std::string>> g_events;  // player -> probe lines

bool ValidCp(uint32_t cp) { return cp != 0 && Memory::Contains(cp, 0x138); }
uint32_t PlayerOf(uint32_t fighter) { return Memory::Contains(fighter + kFighterPlayer, 4) ? Memory::Read32(fighter + kFighterPlayer) : 0; }

void Event(uint32_t player, const std::string& text) {
    if (status_probe::Armed()) g_events[player].push_back(text);
}

// A rule's status or item effect is on, and its order byte (statuses: vanilla +0x104 + id, side slots the block's).
bool On(uint32_t cp, const Rule& r, uint32_t* order) {
    if (order != nullptr) *order = 0;
    if (r.kind == Kind::Status) {
        const std::optional<status_side::Slot> slot = status_side::Read(cp, r.id);
        if (!slot || slot->active == 0) return false;
        if (order != nullptr) *order = r.id <= 0x12 ? Memory::Read8(cp + kCpOrder + r.id) : slot->order;
        return true;
    }
    if (r.id < item_effects::kVanillaSlots) return Memory::Read32(cp + kEffectSlots + 8 * r.id) != 0;
    return item_effects::Active() && item_effects::Value(cp, r.id) != 0;
}

void WriteVec(uint32_t at, float x, float y, float z) {
    Memory::WriteFloat32(at, x);
    Memory::WriteFloat32(at + 4, y);
    Memory::WriteFloat32(at + 8, z);
}

bool Paused(uint32_t fighter) {
    return (Memory::Read32(fighter + 0x28) & 0x600u) != 0 || (Memory::Read32(fighter + 0x2C) & 0x4000000u) == 0 ||
           (Memory::Read32(fighter + 0x22C) & 0x200000u) != 0;
}

uint32_t SlotAt(const Active& a, uint32_t i) { return a.block + kSlotSize * i; }
bool InUse(uint32_t slot) { return (Memory::Read32(slot + kSlotFlags) & kInUse) != 0; }

void Release(const CpuContext& cpu, Active& a) {
    for (uint32_t i = 0; i < a.capacity; ++i) {
        const uint32_t slot = SlotAt(a, i);
        if (InUse(slot)) OpgaGuest::Call(cpu, kRelease, {slot});
    }
}

void PlayCue(uint32_t player, const Rule& r, const std::string& cueName, const char* when) {
    if (cueName.empty()) return;
    std::string why;
    const sound::Cue* cue = sound::Live().Find(r.soundMod, cueName, &why);
    if (cue == nullptr) {
        Event(player, "sound: P" + std::to_string(player + 1) + " " + r.stringId + " " + when + " " + cueName + " not found (" + why + ")");
        return;
    }
    const sound::PlayResult res = sound::Live().Play(*cue);
    const std::string state = res.state == sound::PlayResult::State::Playing ? "playing" + (res.slotIndex >= 0 ? " slot " + std::to_string(res.slotIndex) : std::string())
                              : res.state == sound::PlayResult::State::Busy ? "busy"
                                                                             : "failed" + (res.why.empty() ? std::string() : " (" + res.why + ")");
    Event(player, "sound.play: P" + std::to_string(player + 1) + " " + r.stringId + " " + when + " " + cue->Id() + " " + state);
}

// ---- particles, models, sounds (status.fx_after) ----

void OnFx(item_effects::FxAfter& f) {
    if (!ValidCp(f.cp) || f.cpu == nullptr || g_scratch == 0) return;
    const uint32_t player = PlayerOf(f.fighter);
    const std::string who = "P" + std::to_string(player + 1);
    for (size_t i = 0; i < g_rules.rules.size(); ++i) {
        const Rule& r = g_rules.rules[i];
        const bool on = On(f.cp, r, nullptr);
        auto it = g_active.find({f.fighter, i});
        if (!on) {
            if (it == g_active.end() || !it->second.on) continue;
            Active& a = it->second;
            Release(*f.cpu, a);
            a.on = false;
            Event(player, "look: " + who + " " + r.stringId + " off after " + std::to_string(a.frames) + " frames (" +
                              std::to_string(a.creates) + " creates)");
            PlayCue(player, r, a.look.endCue, "end");
            continue;
        }
        Active& a = g_active[{f.fighter, i}];
        if (!a.on) {
            LookCtx ctx{f.fighter, player, r.kind, r.id, r.stringId};
            a.look = look.Call(r.stringId, ctx, [&r](LookCtx&) { return r.look; });
            std::vector<uint32_t> skip;
            if (a.look.frozenParts) {
                const uint32_t def = Memory::Read32(f.cp);
                for (uint32_t k = 0; k < 8 && Memory::Contains(def + 0x2C + k, 1); ++k) {
                    const uint8_t part = Memory::Read8(def + 0x2C + k);
                    if (part == 0) break;
                    skip.push_back(part);
                }
            }
            a.modelParts.clear();
            if (a.look.model) {
                const bool vanilla = !statuses::CommonModelName(*a.look.model).empty();
                if (vanilla || g_composed.count(*a.look.model) != 0) a.modelParts = ModelParts(a.look, skip);
                else Event(player, "look: " + who + " " + r.stringId + " model " + Hex(*a.look.model) + " not composed into battle.pac (not made)");
            }
            const uint32_t need = static_cast<uint32_t>(a.look.particles.size() + a.modelParts.size());
            if (need > a.capacity) {
                a.block = modram::AllocateQuiet(kSlotSize * need, kOwner, "look slots " + r.stringId, 0x20);
                a.capacity = a.block != 0 ? need : 0;
                for (uint32_t k = 0; k < kSlotSize * a.capacity; k += 4) Memory::Write32(a.block + k, 0);
            }
            a.on = true;
            a.frames = 0;
            a.creates = 0;
            Event(player, "look: " + who + " " + r.stringId + " on (" + std::to_string(a.look.particles.size()) + " particle(s), " +
                              std::to_string(a.modelParts.size()) + " model(s))");
            PlayCue(player, r, a.look.startCue, "start");
        }
        ++a.frames;
        if (a.capacity == 0) continue;
        const uint32_t pos = g_scratch, rot = g_scratch + 0xC, scale = g_scratch + 0x18;
        const bool paused = Paused(f.fighter);
        const bool follow = (Memory::Read32(f.fighter + 0x3C) & 1u) == 0;
        uint32_t n = 0;
        // The part's world position (GetPartPosition leaves it unchanged and returns 0 for a missing part: such a slot
        // is not made, and a made one is not moved).
        const auto place = [&](uint32_t part) { return OpgaGuest::Call(*f.cpu, kGetPartPosition, {f.fighter, part, pos}) != 0; };
        for (const statuses::LookParticle& p : a.look.particles) {
            const uint32_t slot = SlotAt(a, n++);
            const bool found = place(p.part);
            if (!InUse(slot)) {
                if (!found) continue;
                const uint32_t bank = p.bank == kOwnBank ? Memory::Read32(kOwnBankTable + 4 * (player & 1)) : p.bank;
                const uint32_t made = OpgaGuest::Call(*f.cpu, kCreateParticle, {slot, bank, p.index, pos, 0, 0});
                if (a.creates++ == 0 || made == 0) {
                    Event(player, "look: " + who + " " + r.stringId + " particle " + Hex(bank) + "/" + Hex(p.index) + " on part " + Hex(p.part) +
                                      (made != 0 ? " created" : " not created (CreateParticle returned 0)"));
                }
                continue;
            }
            if (follow && found) OpgaGuest::Call(*f.cpu, kSetSrt, {slot, pos, 0, 0});
            OpgaGuest::Call(*f.cpu, kSetPaused, {slot, paused ? 1u : 0u});
        }
        for (const uint32_t part : a.modelParts) {
            const uint32_t slot = SlotAt(a, n++);
            const bool found = place(part);
            if (!InUse(slot)) {
                if (!found) continue;
                // A rotation of the runtime's own sequence (the game's rand 80226D54 stays untouched), scale 1.
                const float step = 0.7853982f;
                const uint32_t t = g_turn++;
                WriteVec(rot, step * static_cast<float>(t % 8) - 3.1415927f, step * static_cast<float>((t / 8) % 8) - 3.1415927f,
                         step * static_cast<float>((t * 3) % 8) - 3.1415927f);
                WriteVec(scale, 1.0f, 1.0f, 1.0f);
                const uint32_t made = OpgaGuest::Call(*f.cpu, kCreateModelDefault, {slot, *a.look.model, 0xFFFFFFFFu, pos, rot, scale});
                ++a.creates;
                Event(player, "look: " + who + " " + r.stringId + " model " + Hex(*a.look.model) + " on part " + Hex(part) +
                                  (made != 0 ? " created" : " not created (CreateModelDefault returned 0)"));
                continue;
            }
            if (found) OpgaGuest::Call(*f.cpu, kSetSrt, {slot, pos, 0, 0});
            OpgaGuest::Call(*f.cpu, kSetPaused, {slot, paused ? 1u : 0u});
        }
    }
}

// fighter.param_reset: Create (a new battle's fighter; BattleEffect::ReleaseAll / Destroy released the last battle's
// slots) forgets the fighter's activations; Reset (a round) lets the next frame release what went off.
void OnParamReset(points::fighter::ParamReset& r) {
    if (!r.create || r.fighter == 0) return;
    for (auto it = g_active.begin(); it != g_active.end(); ++it) {
        if (it->first.first != r.fighter) continue;
        Active& a = it->second;
        for (uint32_t k = 0; a.block != 0 && k < kSlotSize * a.capacity; k += 4) Memory::Write32(a.block + k, 0);
        a.on = false;
    }
    g_tint.erase(r.fighter);
}

// ---- the tint (UpdateTint) ----

uint32_t GameOrder(uint32_t cp, uint8_t mode) {
    const auto order = [cp](uint32_t id) { return static_cast<uint32_t>(Memory::Read8(cp + kCpOrder + id)); };
    switch (mode) {
        case 6: return order(2);
        case 5: return order(4);
        case 7: return std::max(order(1), order(6));
        default: return 0;
    }
}

void UpdateTintEntry(CpuContext* cpu) {
    const uint32_t fighter = cpu->gpr[3];
    const bool listen = g_rules.anyTint || tint.HasSubscribers();
    if (!listen || g_scratch == 0 || !Memory::Contains(fighter + kTintMode, 1) || !ValidCp(Memory::Read32(fighter + kFighterCp))) {
        HookHub::Next(site::game_CharaStateFx__UpdateTint)(cpu);
        return;
    }
    const CpuContext entry = *cpu;
    const uint8_t pre = Memory::Read8(fighter + kTintMode);
    HookHub::Next(site::game_CharaStateFx__UpdateTint)(cpu);
    const uint8_t post = Memory::Read8(fighter + kTintMode);
    const uint32_t cp = Memory::Read32(fighter + kFighterCp);
    const uint32_t player = PlayerOf(fighter);
    std::vector<TintCandidate> on;
    for (size_t i = 0; i < g_rules.rules.size(); ++i) {
        const auto it = g_active.find({fighter, i});
        if (it == g_active.end() || !it->second.on || !it->second.look.tint) continue;
        uint32_t order = 0;
        const Rule& r = g_rules.rules[i];
        if (!On(cp, r, &order)) continue;
        on.push_back({i, *it->second.look.tint, order, r.id, r.kind == Kind::ItemEffect});
    }
    // Nothing to send or take back: the game's tint alone (a loaded look that is not on changes nothing; a resend pending
    // after a look goes on).
    const auto held = g_tint.find(fighter);
    if (on.empty() && (held == g_tint.end() || (!held->second.applied && held->second.resend == 0)) && !tint.HasSubscribers()) return;
    if (OpgaGuest::Call(entry, kTestFlags, {0x10}) != 0) return;   // the game's early return (800822F4)
    TintChoice choice;
    const uint32_t gameOrder = GameOrder(cp, post);
    if (const std::optional<size_t> win = PickTint(on, post, gameOrder)) {
        const Rule& r = g_rules.rules[*win];
        const statuses::LookTint& t = *g_active[{fighter, *win}].look.tint;
        TintState& st = g_tint[fighter];
        choice.apply = true;
        choice.fade = t.fade;
        choice.statusId = r.stringId;
        TintColour(t, st.applied && st.id == r.stringId ? st.frames : 0, choice.colour);
    }
    if (tint.HasSubscribers()) {
        TintCtx ctx{fighter, player, post, gameOrder};
        choice = tint.Apply(ctx, choice);
    }
    TintState& st = g_tint[fighter];
    const std::string who = "P" + std::to_string(player + 1);
    if (choice.apply) {
        const bool fresh = !st.applied || st.id != choice.statusId;
        const bool changed = std::equal(std::begin(choice.colour), std::end(choice.colour), std::begin(st.colour)) == false;
        if (fresh || changed || post != pre) {
            const uint32_t rgba = g_scratch + 0x24;
            for (int k = 0; k < 3; ++k) Memory::Write8(rgba + k, choice.colour[k]);
            Memory::Write8(rgba + 3, 0xFF);
            const int32_t frames = fresh ? choice.fade : 0;
            OpgaGuest::Call(entry, kFadeFighterTint, {player, rgba, static_cast<uint32_t>(frames)});
            if (fresh) {
                char text[200];
                std::snprintf(text, sizeof(text), "tint: %s mode ext %s (%u, %u, %u) fade %d over game mode %u", who.c_str(),
                              choice.statusId.empty() ? "(filter)" : choice.statusId.c_str(), choice.colour[0], choice.colour[1],
                              choice.colour[2], frames, post);
                Event(player, text);
            }
        }
        if (fresh) st.frames = 0;
        st.applied = true;
        st.resend = 0;
        st.id = choice.statusId;
        std::copy(std::begin(choice.colour), std::end(choice.colour), std::begin(st.colour));
        ++st.frames;
    } else if (st.applied || st.resend != 0) {
        // The look's tint ended (applied) or the game has yet to send its mode after one (resend). UpdateTint sent its
        // mode this frame when +0x64DD changed (the stb at 80082640 goes with the call at 80082650), or in the hit
        // flash's first frames (counter +0x64DA below 4: 800823B8 writes 0, so mode 1 is sent every frame).
        const bool sent = post != pre || (post == 1 && Memory::Read16(fighter + kTintCounter) < 4);
        const std::string id = st.id;
        if (st.applied) Event(player, "tint: " + who + " mode game " + std::to_string(post) + " again (" + id + " off)");
        if (sent) {
            // What FadeFighterTint got: its frames left in the Battle work (frames < 1 stores 0), before UpdateMain.
            const uint32_t work = Memory::Read32(kBattleWork);
            const bool readable = Memory::Contains(work + kWorkFadeEnabled + player, 1);
            const int32_t left = readable ? static_cast<int32_t>(Memory::Read32(work + kWorkFadeFrames + 4 * player)) : -1;
            const std::optional<int32_t> table = GameFade(post == 1 ? 0 : pre, post);
            char text[200];
            std::snprintf(text, sizeof(text), "tint: %s game mode %u sent after mode %u, fade %d (UpdateTint's %s)%s", who.c_str(), post, pre, left,
                          table ? std::to_string(*table).c_str() : "leftover r29",
                          readable && Memory::Read8(work + kWorkFadeEnabled + player) == 0 ? " (fade disabled)" : "");
            Event(player, text);
            st = TintState{};
        } else {
            // The game kept `post` without sending it: a status mode it did not pick makes UpdateTint send its mode on
            // the next frame by its own path (GameFade: a defined frame count, not UpdatePreAction's r29).
            const auto statusOn = [cp](uint32_t sid) {
                const std::optional<status_side::Slot> s = status_side::Read(cp, sid);
                return s && s->active != 0;
            };
            const uint8_t mode = ResendMode(post, statusOn(1) || statusOn(6), statusOn(2), statusOn(4));
            Memory::Write8(fighter + kTintMode, mode);
            if (!st.applied) Event(player, "tint: " + who + " game mode " + std::to_string(post) + " not sent; mode " + std::to_string(mode) + " written again");
            st = TintState{};
            st.resend = mode;
            st.id = id;
        }
    }
}

// ---- the status probe's lines ----

void ProbeChanges(const status_probe::Fighter& f, std::vector<std::string>& lines) {
    auto it = g_events.find(f.player);
    if (it == g_events.end()) return;
    for (const std::string& line : it->second) lines.push_back(line);
    it->second.clear();
}
void ProbeReset(const status_probe::Fighter&) {}
std::string ProbeSnapshot(const status_probe::Fighter&) { return std::string(); }

}  // namespace

void Attach() {
    const OwnerId owner = HookHub::RegisterOwner(kOwner, Tier::Runtime);
    HookHub::AttachRuntime(site::game_CharaStateFx__UpdateTint, &UpdateTintEntry, "runtime:status-look UpdateTint");
    item_effects::fxAfter.Subscribe(owner, [](item_effects::FxAfter& f) {
        if (g_listen) OnFx(f);
    });
    points::fighter::paramReset.Subscribe(owner, [](points::fighter::ParamReset& r) {
        if (g_listen) OnParamReset(r);
    });
    status_probe::AddExtra({&ProbeChanges, &ProbeReset, &ProbeSnapshot});
}

void Plan(statuses::Plan& plan, std::vector<ReportLine>& report) {
    g_models = AssignModels(plan, report);
    g_rules = FromPlan(plan, look.Keys());
    g_active.clear();
    g_tint.clear();
    g_listen = g_rules.live || tint.HasSubscribers();
    if (!g_listen) return;
    if (g_scratch == 0) g_scratch = modram::AllocateQuiet(0x40, kOwner, "look scratch (pos, rot, scale, rgba)", 0x20);
    std::string text;
    for (const Rule& r : g_rules.rules) {
        text += (text.empty() ? "" : "; ") + r.stringId + statuses::LookText(r.look, true) + statuses::LookText(r.look, false);
    }
    for (const ModelFile& m : g_models) text += "; model " + Hex(m.number) + " " + m.modelEntry + (m.motionEntry.empty() ? "" : " + " + m.motionEntry) + " from " + m.mod;
    std::fprintf(stderr, "[mods] status look: %s\n", text.c_str());
    std::fflush(stderr);
}

const std::vector<ModelFile>& LiveModels() { return g_models; }

void ConfirmComposed(const std::vector<PackEdit>& edits) {
    for (const ModelFile& m : g_models) {
        for (const PackEdit& e : edits) {
            if (e.op == "add" && e.pack == std::string("/") + kBattlePack && e.entry == m.modelEntry) {
                g_composed.insert(m.number);
                std::fprintf(stderr, "[mods] status look: model %s %s added to battle/battle.pac for %s\n", Hex(m.number).c_str(),
                             m.modelEntry.c_str(), m.stringId.c_str());
            }
        }
    }
    std::fflush(stderr);
}

}  // namespace mods::status_look
