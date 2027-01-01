// Stage slot providers 0-5 (mods/stage_slots.h; docs/mod-system-phase5.md H7, H8, step 3): the six provider points,
// their script bindings, the writer of the thunks into the stage.hooks copy and the thunks' dispatch.
#include "mods/stage_slots.h"

#include "mods/script_bindings.h"
#include "mods/thunks.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace mods::stage_slots {

namespace {

SlotPoint g_points[kSlotCount] = {SlotPoint("stage.load"),   SlotPoint("stage.init"),   SlotPoint("stage.handle_event"),
                                  SlotPoint("stage.exit"),   SlotPoint("stage.update"), SlotPoint("stage.draw")};

constexpr const char* kSlotNames[kSlotCount] = {"load", "init", "handle_event", "exit", "update", "draw"};

struct StageState {
    int64_t frame = 0;
    Counts counts;
};

struct State {
    std::mutex mutex;  // Install and the report; the thunks run on the game fiber
    std::map<uint32_t, StageState> stages;
    std::vector<uint32_t> thunks;  // taken by Install
    std::vector<uint32_t> nullWarned;
    std::vector<std::string> loadStages;  // SetLoadListener (phase 5 step 5)
    LoadListener loadListener;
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

uint32_t ReadWord(const tables::GuestMemory& memory, uint32_t address, bool& ok) {
    uint8_t b[4] = {};
    ok = memory.Read(address, b, 4);
    return (uint32_t{b[0]} << 24) | (uint32_t{b[1]} << 16) | (uint32_t{b[2]} << 8) | b[3];
}

bool WriteWord(tables::GuestMemory& memory, uint32_t address, uint32_t value) {
    const uint8_t b[4] = {static_cast<uint8_t>(value >> 24), static_cast<uint8_t>(value >> 16),
                          static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value)};
    return memory.Write(address, b, 4);
}

// The game's function of the slot, with the registers of the call. A null word does nothing (no record has one among
// slots 0-5; the game would branch to 0).
void RunGame(const Installed& at, const CpuContext& entry, CpuContext* cpu) {
    if (at.word == 0) {
        State& state = Live();
        bool first = false;
        {
            std::lock_guard<std::mutex> lock(state.mutex);
            const uint32_t key = at.id * kSlotCount + at.slot;
            if (std::find(state.nullWarned.begin(), state.nullWarned.end(), key) == state.nullWarned.end()) {
                state.nullWarned.push_back(key);
                first = true;
            }
        }
        if (first) {
            std::fprintf(stderr, "[stage-slots] %s of %s (%s): the record's word is 0, vanilla() does nothing\n",
                         PointName(at.slot), at.stage.c_str(), Hex(at.id).c_str());
        }
        return;
    }
    const uint32_t r3 = detail::CallGame(at.word, entry);
    if (cpu != nullptr) cpu->gpr[3] = r3;
}

void Dispatch(const Installed& at, CpuContext* cpu) {
    const CpuContext entry = *cpu;
    Call call;
    call.stage = at.stage;
    call.id = at.id;
    call.stageMan = entry.gpr[3];
    if (at.slot == Load) call.work = entry.gpr[4];
    if (at.slot == HandleEvent) call.event = static_cast<int32_t>(entry.gpr[4]);
    call.cpu = cpu;
    State& state = Live();
    StageState* stage = nullptr;
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        stage = &state.stages[at.id];
        if (at.slot == Init) stage->frame = 0;
        if (at.slot == Update) ++stage->frame;
        ++stage->counts.calls[at.slot];
        call.frame = stage->frame;
    }
    g_points[at.slot].Call(at.stage, call, [&](Call&) {
        {
            std::lock_guard<std::mutex> lock(state.mutex);
            ++stage->counts.vanilla[at.slot];
        }
        RunGame(at, entry, cpu);
    });
    if (at.slot == Load) {
        // Phase 5 step 5: the gimmick registration, after the base's Load registered its own types.
        LoadListener listener;
        {
            std::lock_guard<std::mutex> lock(state.mutex);
            if (std::find(state.loadStages.begin(), state.loadStages.end(), at.stage) != state.loadStages.end()) {
                listener = state.loadListener;
            }
        }
        if (listener) listener(call);
    }
    if (at.slot == Exit) {
        // The stage's unload: one line with what its thunks saw since the boot.
        std::string text;
        {
            std::lock_guard<std::mutex> lock(state.mutex);
            for (uint32_t s = 0; s < kSlotCount; ++s) {
                text += (s ? ", " : "") + std::string(kSlotNames[s]) + " " + std::to_string(stage->counts.calls[s]) + "/" +
                        std::to_string(stage->counts.vanilla[s]);
            }
        }
        std::fprintf(stderr, "[stage-slots] exit of %s (%s): %s (calls / vanilla)\n", at.stage.c_str(), Hex(at.id).c_str(),
                     text.c_str());
        std::fflush(stderr);
    }
}

std::string OwnerText(const SlotPoint& point, const std::string& key) {
    const OwnerId owner = point.Holder(key);
    return owner.Valid() ? HookHub::Owner(owner).id : std::string("?");
}

}  // namespace

const char* PointName(uint32_t slot) {
    return slot < kSlotCount ? g_points[slot].Name() : nullptr;
}

SlotPoint& Point(uint32_t slot) {
    if (slot >= kSlotCount) throw std::out_of_range("stage slot " + std::to_string(slot) + " has no provider point yet");
    return g_points[slot];
}

std::vector<Planned> Plan(const Resolver& resolve) {
    std::vector<Planned> rows;
    for (uint32_t slot = 0; slot < kSlotCount; ++slot) {
        for (const std::string& key : g_points[slot].Keys()) {
            Planned row{key, slot, OwnerText(g_points[slot], key), resolve ? resolve(key) : std::nullopt, {}};
            if (!row.id) {
                row.problem = std::string(PointName(slot)) + ": the key '" + key + "' (" + row.owner +
                              ") names no stage of the stage registry; the provider never runs";
            }
            rows.push_back(std::move(row));
        }
    }
    // Phase 5 step 5: a stage with gimmicks and no stage.load provider still gets the slot 0 thunk (the listener runs
    // after the game's Load). Its unknown key is reported by the gimmick plan, so no problem here.
    std::vector<std::string> loadStages;
    {
        std::lock_guard<std::mutex> lock(Live().mutex);
        loadStages = Live().loadStages;
    }
    for (const std::string& key : loadStages) {
        if (g_points[Load].Provided(key)) continue;
        const std::optional<uint32_t> id = resolve ? resolve(key) : std::nullopt;
        if (id) rows.push_back({key, Load, kLoadListenerOwner, id, {}});
    }
    return rows;
}

void SetLoadListener(std::vector<std::string> stages, LoadListener listener) {
    std::sort(stages.begin(), stages.end());
    stages.erase(std::unique(stages.begin(), stages.end()), stages.end());
    std::lock_guard<std::mutex> lock(Live().mutex);
    Live().loadStages = std::move(stages);
    Live().loadListener = Live().loadStages.empty() ? LoadListener{} : std::move(listener);
}

InstallResult Install(tables::GuestMemory& memory, uint32_t copy, uint32_t rows, uint32_t stride, const Resolver& resolve) {
    InstallResult result;
    if (stride < kRecordWords * 4) {
        result.problems.push_back("stage slots: the stage.hooks copy has records of " + Hex(stride) + " bytes, not 0x4C");
        return result;
    }
    for (const Planned& planned : Plan(resolve)) {
        if (!planned.id) {
            result.problems.push_back(planned.problem);
            continue;
        }
        uint32_t record = 0;
        for (uint32_t row = 0; row < rows; ++row) {
            bool ok = false;
            const uint32_t word0 = ReadWord(memory, copy + row * stride, ok);
            if (!ok || static_cast<int32_t>(word0) < 0) break;
            if (word0 == *planned.id) {
                record = copy + row * stride;
                break;
            }
        }
        if (record == 0) {
            result.problems.push_back(std::string(PointName(planned.slot)) + ": the stage " + planned.stage + " (" +
                                      Hex(*planned.id) + ") has no record in the stage.hooks copy; the provider never runs");
            continue;
        }
        const uint32_t at = record + 4 + planned.slot * 4;
        bool ok = false;
        const uint32_t word = ReadWord(memory, at, ok);
        if (!ok) {
            result.problems.push_back(std::string(PointName(planned.slot)) + ": cannot read " + Hex8(at));
            continue;
        }
        Installed installed{planned.stage, *planned.id, planned.slot, planned.owner, record, 0, word};
        const std::string name = std::string(PointName(planned.slot)) + " " + planned.stage + " (" + planned.owner +
                                 "; record " + Hex(*planned.id) + " slot " + std::to_string(planned.slot) + ", was " +
                                 Hex8(word) + ")";
        installed.thunk = thunks::Allocate(kOwner, name, [installed](CpuContext* cpu) { Dispatch(installed, cpu); });
        if (installed.thunk == 0) {
            result.problems.push_back(std::string(PointName(planned.slot)) + " " + planned.stage +
                                      ": no thunk is free; the slot keeps the game's function");
            continue;
        }
        if (!WriteWord(memory, at, installed.thunk)) {
            thunks::Release(installed.thunk);
            result.problems.push_back(std::string(PointName(planned.slot)) + ": cannot write " + Hex8(at));
            continue;
        }
        {
            std::lock_guard<std::mutex> lock(Live().mutex);
            Live().thunks.push_back(installed.thunk);
        }
        result.installed.push_back(std::move(installed));
    }
    return result;
}

Counts CountsOf(uint32_t id) {
    State& state = Live();
    std::lock_guard<std::mutex> lock(state.mutex);
    const auto it = state.stages.find(id);
    return it == state.stages.end() ? Counts{} : it->second.counts;
}

void Bind() {
    namespace b = ::mods::scripts::bindings;
    for (uint32_t slot = 0; slot < kSlotCount; ++slot) {
        std::vector<b::Field> fields = {b::ReadOnly("stage", &Call::stage), b::ReadOnly("id", &Call::id),
                                        b::ReadOnly("stage_man", &Call::stageMan)};
        if (slot == Load) fields.push_back(b::ReadOnly("work", &Call::work));
        if (slot == HandleEvent) fields.push_back(b::ReadOnly("event", &Call::event));
        if (slot == Update || slot == Draw) fields.push_back(b::ReadOnly("frame", &Call::frame));
        b::Binding binding = b::Provider(g_points[slot], std::move(fields));
        // The base's Load allocates the stage work, Init and Exit set it up and free it (H8).
        binding.vanillaRequired = slot == Load || slot == Init || slot == Exit;
        b::Register(std::move(binding));
    }
}

namespace detail {
void ResetForTests() {
    State& state = Live();
    std::vector<uint32_t> taken;
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        taken = std::move(state.thunks);
        state.thunks.clear();
        state.stages.clear();
        state.nullWarned.clear();
        state.loadStages.clear();
        state.loadListener = {};
    }
    for (const uint32_t thunk : taken) thunks::Release(thunk);
}
}  // namespace detail

}  // namespace mods::stage_slots
