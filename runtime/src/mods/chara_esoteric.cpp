// Secret Attack scenes of extended fighters (runtime/include/mods/chara_esoteric.h; P192).
#include "mods/chara_esoteric.h"

#include "guest_abi/cpu_context.h"
#include "hle/opga/guest_call.h"
#include "memory.h"
#include "mods/chara_content.h"
#include "mods/hook_hub.h"
#include "mods/sites.h"
#include "mods/tables_layout.h"

#include <cstdio>
#include <cstdlib>
#include <optional>
#include <set>
#include <string>

OPGA_SITE(game_EsotericScnplay__UpdateEffectModels)  // 8014DA34
OPGA_SITE(game_EsotericScnplay__UpdateParticles)     // 8014E340
OPGA_SITE(game_EsotericScnplay__InitAnimScheduler)   // 8014F5E0

namespace mods::chara_esoteric {
namespace {

constexpr uint32_t kSecretWorkPtr = 0x803F8778;  // *(r13 - 0x7628): +4 side word, +8 / +0xC the P1 / P2 ids
constexpr uint32_t kGetCharaCode = 0x80073784;   // PrjRoot::GetCharaCode(id) -> the code row
// Scene player object (r3 of the three): +8 the scene data, +0xC the attacker's player, +0x2C the object map.
constexpr uint32_t kScnData = 0x08, kScnPlayer = 0x0C, kScnObjectMap = 0x2C;
// Scene data: counts and arrays of the objects, particle emitters and effect models.
constexpr uint32_t kDataObjects = 0x2C, kDataParticles = 0x30, kDataEffects = 0x34;
constexpr uint32_t kDataObjectArray = 0x44, kDataParticleArray = 0x48, kDataEffectArray = 0x4C;
constexpr uint32_t kObjectSize = 0x124, kParticleSize = 0xD8, kEffectSize = 0x118;
constexpr uint32_t kWorkModelNames = 0x1CC, kWorkModelCount = 0xC8;  // 0x20 bytes per name
constexpr uint32_t kMaxEntries = 256;

bool g_probe = false;
std::set<uint32_t> g_effectsShown, g_particlesShown;  // scene objects whose entries the probe listed

class GuestMemory final : public tables::GuestMemory {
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

std::string Hex(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof(b), "0x%X", v);
    return b;
}

uint32_t Word(uint32_t address) {
    uint32_t v = 0;
    return Memory::TryRead32(address, v) ? v : 0;
}

std::string GuestString(uint32_t address, uint32_t max) {
    std::string s;
    for (uint32_t i = 0; i < max && Memory::Contains(address + i, 1); ++i) {
        const char c = static_cast<char>(Memory::Read8(address + i));
        if (c == '\0') break;
        s += c;
    }
    return s;
}

void Probe(const std::string& text) {
    std::fprintf(stderr, "[chara-probe] esoteric %s\n", text.c_str());
}

// The scene's two players as the three functions see them: the attacker (scene +0xC), the opponent (1 - it), their ids
// (secret work +8 + 4 player) and the codes GetCharaCode answers for them now.
struct Players {
    uint32_t work = 0;
    uint32_t self = 0;
    uint32_t side = 0;  // secret work +4
    uint32_t id[2] = {0, 0};
    std::string code[2];
};

std::optional<Players> ReadPlayers(const CpuContext& caller, uint32_t scn) {
    Players p;
    p.work = Word(kSecretWorkPtr);
    p.self = Word(scn + kScnPlayer);
    if (p.work == 0 || p.self > 1 || !Memory::Contains(p.work, kWorkModelNames)) return std::nullopt;
    p.side = Word(p.work + 4);
    for (uint32_t i = 0; i < 2; ++i) {
        const uint32_t player = i == 0 ? p.self : 1 - p.self;
        p.id[i] = Word(p.work + 8 + 4 * player);
        p.code[i] = GuestString(OpgaGuest::Call(caller, kGetCharaCode, {p.id[i]}), 8);
    }
    return p;
}

bool Has(const std::string& name, const std::string& part) { return !part.empty() && name.find(part) != std::string::npos; }

// UpdateEffectModels' two groups of one entry (8014DB9C-8014DE40): the model group from the name, the motion group from
// the motion name; "self" / "opponent" / "oug" / "none" is which test matched.
std::string EffectGroups(const Players& p, const std::string& name, const std::string& motion) {
    const bool first = p.side == 0;
    std::string model, anime;
    uint32_t m = 0, a = 0;
    if (Has(name, p.code[0])) model = "self", m = first ? (Has(name, "_o_") ? 0xB6 : 0x54) : (Has(name, "_o_") ? 0xC6 : 0x75);
    else if (Has(name, p.code[1])) model = "opponent", m = first ? (Has(name, "_o_") ? 0xC6 : 0x75) : (Has(name, "_o_") ? 0xB6 : 0x54);
    else if (Has(name, "oug_")) model = "oug", m = 0xA6;
    else model = "none";
    if (Has(motion, p.code[0])) anime = "self", a = first ? (Has(motion, "_om_") ? 0xD4 : 0x54) : (Has(motion, "_om_") ? 0xE4 : 0x84);
    else if (Has(motion, p.code[1])) anime = "opponent", a = first ? (Has(motion, "_om_") ? 0xE4 : 0x84) : (Has(motion, "_om_") ? 0xD4 : 0x54);
    else if (Has(motion, "oug_")) anime = "oug", a = 0xC4;
    else anime = "none";
    return "model " + model + " " + Hex(m) + ", motion " + anime + " " + Hex(a);
}

// UpdateParticles' particle set offset of one entry (8014E4F8-8014E5A0).
std::string ParticleGroup(const Players& p, const std::string& name) {
    const bool first = p.side == 0;
    if (Has(name, p.code[0])) return std::string("self +") + (first ? "2" : "4");
    if (Has(name, p.code[1])) return std::string("opponent +") + (first ? "4" : "2");
    return "none +0";
}

std::string ObjectTarget(const Players& p, uint32_t value) {
    if (value == 0xFFFFFFFFu) return "none (0xFFFFFFFF)";
    if ((value & 0xF0000000u) != 0) {
        const uint32_t player = value & 0x0FFFFFFFu;
        return std::string(player == p.self ? "attacker" : "opponent") + " fighter P" + std::to_string(player + 1);
    }
    const uint32_t count = Word(p.work + kWorkModelCount);
    const std::string name = value < count ? GuestString(p.work + kWorkModelNames + 0x20 * value, 0x20) : std::string("?");
    return "model " + std::to_string(value) + " '" + name + "'";
}

// Runs the body with the base's codes in the rows of the added fighters that hold their canonical codes. Returns what
// was swapped ("character 0x20 as luf"), empty when nothing was.
template <typename Body>
std::string WithBaseCodes(Body&& body) {
    const tables::Layout* layout = tables::LinkedLayout();
    if (layout == nullptr || characters::Live().fighters.empty()) {
        body();
        return {};
    }
    GuestMemory memory;
    characters::StageCodeSwap swap(characters::Live(), *layout, memory);
    std::string swapped;
    for (const auto& [id, code] : swap.Swapped()) {
        char part[64];
        std::snprintf(part, sizeof(part), "%scharacter 0x%02X as %s", swapped.empty() ? "" : ", ", id, code.c_str());
        swapped += part;
    }
    body();
    return swapped;
}

uint32_t Count(uint32_t data, uint32_t offset) {
    const uint32_t n = Word(data + offset);
    return n > kMaxEntries ? kMaxEntries : n;
}

void InitAnimSchedulerEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_EsotericScnplay__InitAnimScheduler);
    const CpuContext entry = *cpu;
    const uint32_t scn = cpu->gpr[3];
    std::optional<Players> players;
    const std::string swapped = WithBaseCodes([&] {
        if (g_probe) players = ReadPlayers(entry, scn);
        next(cpu);
    });
    if (!swapped.empty()) std::fprintf(stderr, "[mods] secret attack scene: %s\n", swapped.c_str());
    if (g_probe) {
        g_effectsShown.erase(scn);
        g_particlesShown.erase(scn);
        if (players) {
            Probe("scene: attacker P" + std::to_string(players->self + 1) + " " + Hex(players->id[0]) + " code '" + players->code[0] +
                  "', opponent P" + std::to_string(2 - players->self) + " " + Hex(players->id[1]) + " code '" + players->code[1] +
                  "', side word " + Hex(players->side) + (swapped.empty() ? "" : " (" + swapped + ")"));
            const uint32_t data = Word(scn + kScnData), map = Word(scn + kScnObjectMap);
            const uint32_t n = Count(data, kDataObjects), objects = Word(data + kDataObjectArray);
            for (uint32_t i = 0; i < n; ++i) {
                Probe("object " + std::to_string(i) + " '" + GuestString(objects + kObjectSize * i, 0x20) + "': " +
                      ObjectTarget(*players, Word(map + 4 * i)));
            }
        }
    }
    std::fflush(stderr);
}

void UpdateEffectModelsEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_EsotericScnplay__UpdateEffectModels);
    const CpuContext entry = *cpu;
    const uint32_t scn = cpu->gpr[3];
    WithBaseCodes([&] {
        if (g_probe && g_effectsShown.insert(scn).second) {
            if (const auto players = ReadPlayers(entry, scn)) {
                const uint32_t data = Word(scn + kScnData);
                const uint32_t n = Count(data, kDataEffects), effects = Word(data + kDataEffectArray);
                for (uint32_t i = 0; i < n; ++i) {
                    const uint32_t at = effects + kEffectSize * i;
                    const std::string name = GuestString(at, 0x20), motion = GuestString(at + 0x24, 0x20);
                    Probe("effect " + std::to_string(i) + " '" + name + "' / '" + motion + "': " + EffectGroups(*players, name, motion));
                }
                std::fflush(stderr);
            }
        }
        next(cpu);
    });
}

void UpdateParticlesEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_EsotericScnplay__UpdateParticles);
    const CpuContext entry = *cpu;
    const uint32_t scn = cpu->gpr[3];
    WithBaseCodes([&] {
        if (g_probe && g_particlesShown.insert(scn).second) {
            if (const auto players = ReadPlayers(entry, scn)) {
                const uint32_t data = Word(scn + kScnData);
                const uint32_t n = Count(data, kDataParticles), particles = Word(data + kDataParticleArray);
                for (uint32_t i = 0; i < n; ++i) {
                    const uint32_t at = particles + kParticleSize * i;
                    const std::string name = GuestString(at, 0x20);
                    Probe("particle " + std::to_string(i) + " '" + name + "' emitter " + Hex(Word(at + 0x20)) + " set " +
                          Hex(Word(at + 0x24)) + ": " + ParticleGroup(*players, name));
                }
                std::fflush(stderr);
            }
        }
        next(cpu);
    });
}

}  // namespace

void Attach() {
    const char* probe = std::getenv("OPGA_TEST_CHARA_PROBE");
    g_probe = probe != nullptr && *probe != '\0';
    HookHub::AttachRuntime(site::game_EsotericScnplay__InitAnimScheduler, &InitAnimSchedulerEntry, "OpgaChara_EsotericInitAnimScheduler");
    HookHub::AttachRuntime(site::game_EsotericScnplay__UpdateEffectModels, &UpdateEffectModelsEntry, "OpgaChara_EsotericUpdateEffectModels");
    HookHub::AttachRuntime(site::game_EsotericScnplay__UpdateParticles, &UpdateParticlesEntry, "OpgaChara_EsotericUpdateParticles");
}

}  // namespace mods::chara_esoteric
