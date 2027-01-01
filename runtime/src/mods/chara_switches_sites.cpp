// The game side of the base-keyed character switches (mods/chara_switches.h; docs/mod-system-phase6.md I11, step 11):
// runtime-tier handlers on CharaParam::GetCharaId 80097360 (character.support_class, only its call from Support::Init at
// 80123FA4), PrjRoot::IsCharaInFlagSet 800736E0 (character.flag_set) and PrjRoot::CollectEntrantMasks 80070988
// (character.entrant_masks). Each answer is logged ("[chara-base] ..."), the first 16 of each kind.
#include "mods/chara_switches.h"

#include "guest_abi/cpu_context.h"
#include "hle/opga/guest_call.h"
#include "memory.h"
#include "mods/hook_hub.h"
#include "mods/sites.h"

#include <cstdio>

OPGA_SITE(game_CharaParam__GetCharaId)          // 80097360
OPGA_SITE(game_PrjRoot__IsCharaInFlagSet)       // 800736E0
OPGA_SITE(game_PrjRoot__CollectEntrantMasks)    // 80070988

namespace mods::chara_switches {

namespace {

constexpr uint32_t kSupportClassCall = 0x80123FA8;  // the return address of Support::Init's bl GetCharaId (80123FA4)
constexpr uint32_t kFindByPriority = 0x802587C8;    // Task::FindByPriority(priority) -> the task
constexpr uint32_t kLogLimit = 16;

Fighter Route(uint32_t id) {
    const Router& router = detail::CurrentRouter();
    return router ? router(id) : Fighter{};
}

void Log(uint32_t& count, const std::string& text) {
    if (count++ >= kLogLimit) return;
    std::fprintf(stderr, "[chara-base] %s\n", text.c_str());
    std::fflush(stderr);
}

std::string Hex(uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%X", value);
    return text;
}

uint32_t g_supportLogs = 0, g_flagLogs = 0, g_maskLogs = 0;

// character.support_class: GetCharaId(player) -> Chara +0xC; at 80123FA8 an id of the fighter's class.
void GetCharaIdEntry(CpuContext* cpu) {
    const uint32_t lr = cpu->lr;
    HookHub::Next(site::game_CharaParam__GetCharaId)(cpu);
    if (lr != kSupportClassCall) return;
    const uint32_t id = cpu->gpr[3];
    if (static_cast<int32_t>(id) < 0) return;
    const Fighter fighter = Route(id);
    const uint32_t answer = SupportClassId(fighter, id);
    if (answer == id) return;
    cpu->gpr[3] = answer;
    ++detail::MutableCounters().supportAnswers;
    Log(g_supportLogs, "support_class: " + Hex(id) + " (" + fighter.stringId + ") class " +
                           std::to_string(VanillaSupportClass(answer)) + " (the game's " +
                           std::to_string(VanillaSupportClass(id)) + "): Support::Init's switch gets " + Hex(answer));
}

// character.flag_set: IsCharaInFlagSet(id) answers the id's pirate field.
void IsCharaInFlagSetEntry(CpuContext* cpu) {
    const uint32_t id = cpu->gpr[3];
    HookHub::Next(site::game_PrjRoot__IsCharaInFlagSet)(cpu);
    ++detail::MutableCounters().flagSetCalls;
    const Fighter fighter = Route(id);
    if (!fighter.known) return;
    const uint32_t game = cpu->gpr[3] != 0 ? 1u : 0u;
    const uint32_t answer = fighter.pirate ? 1u : 0u;
    if (answer == game) return;
    cpu->gpr[3] = answer;
    ++detail::MutableCounters().flagSetAnswers;
    Log(g_flagLogs, "flag_set: " + Hex(id) + " (" + fighter.stringId + ") pirate " + std::to_string(answer) +
                        " (the game's " + std::to_string(game) + ")" +
                        (fighter.base >= 0 ? ", base " + Hex(static_cast<uint32_t>(fighter.base)) : std::string()));
}

// character.entrant_masks: the game's body, then the extended entrants by their base's bit.
void CollectEntrantMasksEntry(CpuContext* cpu) {
    const CpuContext entry = *cpu;
    HookHub::Next(site::game_PrjRoot__CollectEntrantMasks)(cpu);
    ++detail::MutableCounters().maskCalls;
    const uint32_t mask = entry.gpr[3];
    const uint32_t outs[4] = {entry.gpr[4], entry.gpr[5], entry.gpr[6], entry.gpr[7]};
    for (const uint32_t out : outs) {
        if (!Memory::Contains(out, 4)) return;
    }
    const uint32_t task = OpgaGuest::Call(entry, kFindByPriority, {0x10});
    if (task == 0 || !Memory::Contains(task + 0x14, 4)) return;
    const uint32_t work = Memory::Read32(task + 0x14);
    if (work == 0 || !Memory::Contains(work, 0x874)) return;
    uint32_t count = Memory::Read32(work + 0x74);
    if (count > 2) count = 2;
    Entrant entrants[2];
    bool extended = false;
    for (uint32_t e = 0; e < count; ++e) {
        const int32_t order = static_cast<int8_t>(Memory::Read8(work + 0x838 + e));
        const uint32_t at = work + 0x7C + static_cast<uint32_t>(order * 0x7C);
        if (!Memory::Contains(at, 4)) return;
        entrants[e].id = Memory::Read32(at);
        entrants[e].fighter = Route(entrants[e].id);
        extended = extended || entrants[e].fighter.extended;
    }
    if (!extended) return;
    Masks body{cpu->gpr[3], Memory::Read32(outs[0]), Memory::Read32(outs[1]), Memory::Read32(outs[3])};
    const Masks out = AddExtendedEntrants(mask, entrants, count, Memory::Read32(work + 0x870), body);
    if (out.result == body.result && out.pirate == body.pirate) return;
    cpu->gpr[3] = out.result;
    Memory::Write32(outs[0], out.won);
    Memory::Write32(outs[1], out.other);
    Memory::Write32(outs[3], out.pirate);
    ++detail::MutableCounters().maskAnswers;
    Log(g_maskLogs, "entrant_masks: mask " + Hex(mask) + " entrants " + Hex(entrants[0].id) +
                        (count > 1 ? " " + Hex(entrants[1].id) : std::string()) + ": result " + Hex(out.result) +
                        " won " + Hex(out.won) + " other " + Hex(out.other) + " pirate " + Hex(out.pirate) +
                        " (the game's result " + Hex(body.result) + ")");
}

}  // namespace

void Attach() {
    HookHub::AttachRuntime(site::game_CharaParam__GetCharaId, &GetCharaIdEntry, "runtime:chara-base support_class");
    HookHub::AttachRuntime(site::game_PrjRoot__IsCharaInFlagSet, &IsCharaInFlagSetEntry, "runtime:chara-base flag_set");
    HookHub::AttachRuntime(site::game_PrjRoot__CollectEntrantMasks, &CollectEntrantMasksEntry,
                           "runtime:chara-base entrant_masks");
}

}  // namespace mods::chara_switches
