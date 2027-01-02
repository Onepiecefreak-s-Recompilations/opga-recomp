// The item-effect side block (mods/item_effects.h; docs/mod-system-phase9.md L3, step 5): the definitions, the side
// blocks in mod RAM and the operations on them. The game side (the handlers, param_reset, the probe lines) is in
// mods/item_effects_guest.cpp, so this part runs in the unit tests on plain guest memory.
#include "mods/item_effects.h"

#include "memory.h"
#include "mods/mod_ram.h"
#include "mods/status_content.h"

#include <cstdio>
#include <utility>

namespace mods::item_effects {

namespace {

std::vector<Definition> g_definitions;
std::map<uint32_t, uint32_t> g_blocks;    // CHARAPARAM -> side block
std::map<uint32_t, uint32_t> g_playerCp;  // player -> its current CHARAPARAM
std::map<uint32_t, uint32_t> g_added;     // fighter -> the +0x230 bits the runtime added last
struct Acts {
    std::map<std::pair<uint32_t, uint32_t>, uint64_t> counts;  // (vanilla slot, caller) -> answers
};
std::map<std::pair<uint32_t, uint32_t>, Acts> g_acts;         // (cp, id)
MirrorFilter g_mirrorFilter = nullptr;
int32_t g_forced = -1, g_hidden = -1;

uint32_t SlotAt(uint32_t cp, uint32_t id) {
    const uint32_t block = BlockOf(cp);
    if (block == 0 || id < kFirstId || id > kLastId) return 0;
    return block + 8 * (id - kFirstId);
}

void Write(uint32_t slot, uint32_t active, int16_t frames) {
    if (slot == 0) return;
    Memory::Write32(slot, active);
    Memory::Write16(slot + 4, static_cast<uint16_t>(frames));
}

// The game's group clear (800927A8-800927FC): slots 0-3 and 9, the active word and the frames.
void ClearVanillaGroup(uint32_t cp) {
    for (uint32_t s = 0; s < kVanillaSlots; ++s) {
        if ((kGroupSlots >> s & 1u) == 0) continue;
        Memory::Write32(cp + kSlots + 8 * s, 0);
        Memory::Write16(cp + kSlots + 8 * s + 4, 0);
    }
}

void ClearExtendedGroup(uint32_t cp, uint32_t except) {
    for (const Definition& d : g_definitions) {
        if (d.group && d.id != except) Clear(cp, d.id);
    }
}

void Set(uint32_t cp, uint32_t id, int16_t frames) {
    const Definition* d = Find(id);
    if (cp == 0 || d == nullptr) return;
    const uint32_t slot = SlotAt(cp, id);
    if (slot == 0) return;
    if (d->group) {
        ClearVanillaGroup(cp);
        ClearExtendedGroup(cp, id);
    }
    Write(slot, 1, d->timed ? frames : 0);
    g_acts.erase({cp, id});
}

}  // namespace

std::vector<Definition> FromPlan(const statuses::Plan& plan) {
    std::vector<Definition> out;
    for (const statuses::Entry& e : plan.effects) {
        if (e.vanilla || e.id < kFirstId || e.id > kLastId) continue;
        Definition d;
        d.id = e.id;
        d.stringId = e.stringId;
        d.duration = e.duration;
        d.timed = e.timed && !(e.duration && *e.duration == 0);
        if (e.duration && *e.duration > 0) d.frames = static_cast<int16_t>(*e.duration > 0x7FFF ? 0x7FFF : *e.duration);
        for (const uint32_t slot : e.actsAs) {
            if (slot < kVanillaSlots) d.actsAs |= 1u << slot;
        }
        d.mirror = e.mirror;
        d.group = e.group == "item";
        out.push_back(std::move(d));
    }
    return out;
}

void Configure(std::vector<Definition> definitions) { g_definitions = std::move(definitions); }
bool Active() { return !g_definitions.empty(); }
const std::vector<Definition>& Definitions() { return g_definitions; }

const Definition* Find(uint32_t id) {
    if (id < kFirstId || id > kLastId) return nullptr;
    for (const Definition& d : g_definitions) {
        if (d.id == id) return &d;
    }
    return nullptr;
}

uint32_t BlockOf(uint32_t cp) {
    const auto it = g_blocks.find(cp);
    return it != g_blocks.end() ? it->second : 0;
}

void OnParamReset(uint32_t cp, uint32_t player, bool create) {
    if (!Active() || cp == 0) return;
    uint32_t block = BlockOf(cp);
    if (create) {
        const auto old = g_playerCp.find(player);
        if (old != g_playerCp.end() && old->second != cp) {
            const auto it = g_blocks.find(old->second);
            if (it != g_blocks.end()) {
                modram::Free(it->second);
                g_blocks.erase(it);
            }
        }
        g_playerCp[player] = cp;
        if (block == 0) {
            block = modram::AllocateQuiet(kBlockSize, "runtime:item-effects", "item-effect side block of P" + std::to_string(player + 1), 8);
            if (block == 0) return;
            g_blocks[cp] = block;
        }
    }
    if (block == 0) return;
    for (uint32_t i = 0; i < kBlockSize; i += 4) Memory::Write32(block + i, 0);
    for (auto it = g_acts.begin(); it != g_acts.end();) it = it->first.first == cp ? g_acts.erase(it) : std::next(it);
}

void ForgetAll() {
    for (const auto& [cp, block] : g_blocks) modram::Free(block);
    g_blocks.clear();
    g_playerCp.clear();
    g_added.clear();
    g_acts.clear();
}

void SetFor(uint32_t cp, uint32_t id, int16_t frames) { Set(cp, id, frames); }

void SetDefault(uint32_t cp, uint32_t id) {
    const Definition* d = Find(id);
    if (d != nullptr) Set(cp, id, d->frames);
}

void Clear(uint32_t cp, uint32_t id) { Write(SlotAt(cp, id), 0, 0); }

uint32_t Value(uint32_t cp, uint32_t id) {
    const uint32_t slot = SlotAt(cp, id);
    return slot != 0 ? Memory::Read32(slot) : 0;
}

int16_t Timer(uint32_t cp, uint32_t id) {
    const uint32_t slot = SlotAt(cp, id);
    return slot != 0 ? static_cast<int16_t>(Memory::Read16(slot + 4)) : 0;
}

// CharaParam::Update's rule (8009356C-8009363C): frames 0 never runs out; else frames - 1, and at <= 0 the slot ends.
void Countdown(uint32_t cp) {
    const uint32_t block = BlockOf(cp);
    if (block == 0) return;
    for (const Definition& d : g_definitions) {
        const uint32_t slot = block + 8 * (d.id - kFirstId);
        int16_t frames = static_cast<int16_t>(Memory::Read16(slot + 4));
        if (frames == 0) continue;
        frames = static_cast<int16_t>(frames - 1);
        Memory::Write16(slot + 4, static_cast<uint16_t>(frames));
        if (frames <= 0) Memory::Write32(slot, 0);
    }
}

void AfterVanillaSet(uint32_t cp, uint32_t slot) {
    if (cp == 0 || slot >= kVanillaSlots || (kGroupSlots >> slot & 1u) == 0) return;
    ClearExtendedGroup(cp, 0);
}

void AfterVanillaClear(uint32_t cp, uint32_t slot) {
    if (cp == 0 || slot >= kVanillaSlots) return;
    for (const Definition& d : g_definitions) {
        if ((d.actsAs >> slot & 1u) != 0 && Value(cp, d.id) != 0) Clear(cp, d.id);
    }
}

uint32_t ActingFor(uint32_t cp, uint32_t slot) {
    if (slot >= kVanillaSlots || BlockOf(cp) == 0) return 0;
    for (const Definition& d : g_definitions) {
        if ((d.actsAs >> slot & 1u) != 0 && Value(cp, d.id) != 0) return d.id;
    }
    return 0;
}

uint32_t MirrorBits(uint32_t cp) {
    if (BlockOf(cp) == 0) return 0;
    uint32_t bits = 0;
    for (const Definition& d : g_definitions) {
        if (Value(cp, d.id) == 0) continue;
        bits |= g_mirrorFilter != nullptr ? g_mirrorFilter(cp, d, d.mirror) : d.mirror;
    }
    return bits;
}

void MirrorBefore(uint32_t fighter) {
    const auto it = g_added.find(fighter);
    if (it == g_added.end() || it->second == 0) return;
    Memory::Write32(fighter + kMirror, Memory::Read32(fighter + kMirror) & ~it->second);
    it->second = 0;
}

void MirrorAfter(uint32_t fighter) {
    const uint32_t cp = Memory::Read32(fighter + kCp);
    const uint32_t bits = MirrorBits(cp);
    if (bits == 0) {
        g_added.erase(fighter);
        return;
    }
    const uint32_t word = Memory::Read32(fighter + kMirror);
    g_added[fighter] = bits & ~word;
    Memory::Write32(fighter + kMirror, word | bits);
}

void SetMirrorFilter(MirrorFilter filter) { g_mirrorFilter = filter; }
void ForceValue(int32_t slot) { g_forced = slot; }
void HideValue(int32_t slot) { g_hidden = slot; }
int32_t ForcedValue() { return g_forced; }
int32_t HiddenValue() { return g_hidden; }

void Record(uint32_t cp, uint32_t id, uint32_t slot, uint32_t caller) { ++g_acts[{cp, id}].counts[{slot, caller}]; }

// Used by the probe lines (mods/item_effects_guest.cpp).
std::map<std::pair<uint32_t, uint32_t>, uint64_t> ActsOf(uint32_t cp, uint32_t id) {
    const auto it = g_acts.find({cp, id});
    return it != g_acts.end() ? it->second.counts : std::map<std::pair<uint32_t, uint32_t>, uint64_t>{};
}

std::string CallerName(uint32_t returnAddress) {
    struct Call {
        uint32_t lr;
        const char* name;
    };
    // GetStatusValue 80092728's callers (bl + 4); Ghidra opga, read-only, 2027-01-01.
    static constexpr Call kCalls[] = {
        {0x80024364, "CmdBranch"},        {0x80027A68, "OnStateCommand"},  {0x80027C24, "OnStateCommand"},
        {0x80027C38, "OnStateCommand"},   {0x80027C74, "OnStateCommand"},  {0x8002F25C, "AirJumpMain"},
        {0x8002F270, "AirJumpMain"},      {0x8002F5C4, "JumpMain"},        {0x8002F5D8, "JumpMain"},
        {0x8002FFA4, "GetMoveSpeedRate"}, {0x8002FFB8, "GetMoveSpeedRate"}, {0x8002FFF8, "GetMoveSpeedRate"},
        {0x80031110, "StandMain"},        {0x80031648, "DashMain"},        {0x800316E8, "DashMain"},
        {0x800316FC, "DashMain"},         {0x80031E34, "GuardMain"},       {0x80031E50, "GuardMain"},
        {0x8003289C, "AttackMain"},       {0x800328DC, "AttackMain"},      {0x80032940, "AttackMain"},
        {0x800329D4, "AttackMain"},       {0x80034650, "CheckCommand"},    {0x80034668, "CheckCommand"},
        {0x8003E260, "TryArmorAbsorb"},   {0x8003E3E8, "TryArmorAbsorb"},  {0x80085184, "CharaStateFx::Update"},
    };
    for (const Call& c : kCalls) {
        if (c.lr == returnAddress) return c.name;
    }
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08X", returnAddress);
    return text;
}

std::string SlotsText(uint32_t cp) {
    std::string text;
    if (BlockOf(cp) == 0) return text;
    for (const Definition& d : g_definitions) {
        if (Value(cp, d.id) == 0) continue;
        char id[16];
        std::snprintf(id, sizeof(id), "0x%X", d.id);
        text += (text.empty() ? "" : ", ") + std::string(id) + " " + d.stringId + " left " + std::to_string(Timer(cp, d.id));
    }
    return text;
}

}  // namespace mods::item_effects
