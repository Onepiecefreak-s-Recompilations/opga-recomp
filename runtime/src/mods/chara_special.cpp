// Fighter special slots (mods/chara_special.h; docs/mod-system-phase6.md I12, step 11): the provider points, their script
// bindings, the writer of the thunks into the character.special_hooks copy and the thunks' dispatch (the H7 pattern of
// mods/stage_slots.cpp).
#include "mods/chara_special.h"

#include "mods/script_bindings.h"
#include "mods/thunks.h"

#include <cstdio>
#include <map>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace mods::chara_special {

namespace {

SlotPoint g_init("fighter.special.init"), g_release("fighter.special.release"), g_update("fighter.special.update");
SlotPoint* const kPoints[kSlotCount] = {&g_init, &g_release, &g_update};
constexpr const char* kSlotNames[kSlotCount] = {"init", "release", "update"};

struct FighterState {
    int64_t frame = 0;
    Counts counts;
};

struct State {
    std::mutex mutex;  // Install and the ko line; the thunks run on the game fiber
    std::map<uint32_t, FighterState> fighters;
    std::vector<Installed> installed;
};

State& Live() {
    static State state;
    return state;
}

std::string Hex(uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%X", value);
    return text;
}

std::string Hex8(uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08X", value);
    return text;
}

uint32_t ReadCopyWord(const tables::GuestMemory& memory, uint32_t address, bool& ok) {
    uint8_t b[4] = {};
    ok = memory.Read(address, b, 4);
    return (uint32_t{b[0]} << 24) | (uint32_t{b[1]} << 16) | (uint32_t{b[2]} << 8) | b[3];
}

bool WriteCopyWord(tables::GuestMemory& memory, uint32_t address, uint32_t value) {
    const uint8_t b[4] = {static_cast<uint8_t>(value >> 24), static_cast<uint8_t>(value >> 16),
                          static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value)};
    return memory.Write(address, b, 4);
}

uint32_t Word(uint32_t address) {
    uint32_t value = 0;
    return address != 0 && detail::ReadWord(address, value) ? value : 0;
}

void Dispatch(const Installed& at, CpuContext* cpu) {
    const CpuContext entry = *cpu;
    Call call;
    call.fighter = at.fighter;
    call.id = at.id;
    call.work = entry.gpr[3];
    call.row = entry.gpr[4];
    call.player = Word(call.work + 8);
    call.cpu = cpu;
    State& state = Live();
    FighterState* fighter = nullptr;
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        fighter = &state.fighters[at.id];
        if (at.slot == Init) fighter->frame = 0;
        if (at.slot == Update) ++fighter->frame;
        ++fighter->counts.calls[at.slot];
        call.frame = fighter->frame;
    }
    kPoints[at.slot]->Call(at.fighter, call, [&](Call&) {
        {
            std::lock_guard<std::mutex> lock(state.mutex);
            ++fighter->counts.vanilla[at.slot];
            if (at.word != 0) ++fighter->counts.nonzero[at.slot];
        }
        if (at.word != 0) detail::CallGame(at.word, entry);  // 0: the game calls nothing either
    });
    // The callers use no result; r3 stays the fighter as after the game's own call of a 0 word.
    cpu->gpr[3] = entry.gpr[3];
}

}  // namespace

const char* PointName(uint32_t slot) { return slot < kSlotCount ? kPoints[slot]->Name() : nullptr; }

SlotPoint& Point(uint32_t slot) {
    if (slot >= kSlotCount) throw std::out_of_range("fighter special slot " + std::to_string(slot) + " does not exist");
    return *kPoints[slot];
}

std::vector<Planned> Plan(const Resolver& resolve) {
    std::vector<Planned> rows;
    for (uint32_t slot = 0; slot < kSlotCount; ++slot) {
        for (const std::string& key : kPoints[slot]->Keys()) {
            const OwnerId holder = kPoints[slot]->Holder(key);
            Planned row{key, slot, holder.Valid() ? HookHub::Owner(holder).id : std::string("?"),
                        resolve ? resolve(key) : std::nullopt, {}};
            if (!row.id) {
                row.problem = std::string(PointName(slot)) + ": the key '" + key + "' (" + row.owner +
                              ") names no fighter of the character registry; the provider never runs";
            }
            rows.push_back(std::move(row));
        }
    }
    return rows;
}

InstallResult Install(tables::GuestMemory& memory, uint32_t copy, uint32_t rows, uint32_t stride, const Resolver& resolve) {
    InstallResult result;
    if (stride < kRowBytes) {
        result.problems.push_back("fighter special slots: the character.special_hooks copy has rows of " + Hex(stride) +
                                  " bytes, not 0xC");
        return result;
    }
    for (const Planned& planned : Plan(resolve)) {
        if (!planned.id) {
            result.problems.push_back(planned.problem);
            continue;
        }
        if (*planned.id >= rows) {
            result.problems.push_back(std::string(PointName(planned.slot)) + ": the fighter " + planned.fighter + " (" +
                                      Hex(*planned.id) + ") has no row in the character.special_hooks copy (" +
                                      std::to_string(rows) + " rows); the provider never runs");
            continue;
        }
        const uint32_t row = copy + *planned.id * stride;
        const uint32_t at = row + planned.slot * 4;
        bool ok = false;
        const uint32_t word = ReadCopyWord(memory, at, ok);
        if (!ok) {
            result.problems.push_back(std::string(PointName(planned.slot)) + ": cannot read " + Hex8(at));
            continue;
        }
        Installed installed{planned.fighter, *planned.id, planned.slot, planned.owner, row, 0, word};
        const std::string name = std::string(PointName(planned.slot)) + " " + planned.fighter + " (" + planned.owner +
                                 "; row " + Hex(*planned.id) + " word " + std::to_string(planned.slot) + ", was " +
                                 Hex8(word) + ")";
        installed.thunk = thunks::Allocate(kOwner, name, [installed](CpuContext* cpu) { Dispatch(installed, cpu); });
        if (installed.thunk == 0) {
            result.problems.push_back(std::string(PointName(planned.slot)) + " " + planned.fighter +
                                      ": no thunk is free; the word keeps the game's function");
            continue;
        }
        if (!WriteCopyWord(memory, at, installed.thunk)) {
            thunks::Release(installed.thunk);
            result.problems.push_back(std::string(PointName(planned.slot)) + ": cannot write " + Hex8(at));
            continue;
        }
        {
            std::lock_guard<std::mutex> lock(Live().mutex);
            Live().installed.push_back(installed);
        }
        result.installed.push_back(std::move(installed));
    }
    return result;
}

std::vector<Installed> InstalledSlots() {
    std::lock_guard<std::mutex> lock(Live().mutex);
    return Live().installed;
}

Counts CountsOf(uint32_t id) {
    State& state = Live();
    std::lock_guard<std::mutex> lock(state.mutex);
    const auto it = state.fighters.find(id);
    return it == state.fighters.end() ? Counts{} : it->second.counts;
}

void Bind() {
    namespace b = ::mods::scripts::bindings;
    for (uint32_t slot = 0; slot < kSlotCount; ++slot) {
        std::vector<b::Field> fields = {b::ReadOnly("fighter", &Call::fighter), b::ReadOnly("id", &Call::id),
                                        b::ReadOnly("player", &Call::player), b::ReadOnly("work", &Call::work)};
        if (slot == Update) fields.push_back(b::ReadOnly("frame", &Call::frame));
        b::Binding binding = b::Provider(*kPoints[slot], std::move(fields));
        binding.vanillaRequired = slot == Init || slot == Release;
        b::Register(std::move(binding));
    }
}

namespace detail {
void ResetForTests() {
    State& state = Live();
    std::vector<uint32_t> taken;
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        for (const Installed& at : state.installed) taken.push_back(at.thunk);
        state.installed.clear();
        state.fighters.clear();
    }
    for (const uint32_t thunk : taken) thunks::Release(thunk);
}
}  // namespace detail

std::vector<std::string> CountLines() {
    std::vector<std::string> lines;
    std::map<uint32_t, std::string> keys;
    for (const Installed& at : InstalledSlots()) keys[at.id] = at.fighter;
    for (const auto& [id, key] : keys) {
        const Counts c = CountsOf(id);
        std::string text = key + " (" + Hex(id) + "):";
        for (uint32_t s = 0; s < kSlotCount; ++s) {
            text += std::string(s == 0 ? " " : ", ") + kSlotNames[s] + " " + std::to_string(c.calls[s]) + "/" +
                    std::to_string(c.vanilla[s]) + "/" + std::to_string(c.nonzero[s]);
        }
        lines.push_back(text + " (calls / vanilla / game word)");
    }
    return lines;
}

}  // namespace mods::chara_special
