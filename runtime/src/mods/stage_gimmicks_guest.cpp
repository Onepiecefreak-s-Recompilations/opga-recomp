// The game side of the gimmick thunks (mods/stage_gimmicks.h): guest memory through Memory, vanilla() through
// guest_call.h with the registers of the game's call (the object's callback builds its frame below the caller's stack as
// after the bctrl), and the OPGA_TEST_GIMMICK_PROBE type-row probe (tests only).
#include "mods/stage_gimmicks.h"

#include "hle/opga/guest_call.h"
#include "memory.h"
#include "mods/points/battle.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace mods::stage_gimmicks {

namespace {

class GameMemoryImpl final : public tables::GuestMemory {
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

namespace battle = ::mods::points::battle;

constexpr int64_t kProbeFrame = 60;  // fight frames after the test entry's anchor (parameter +0x180 bit 1)
std::vector<uint32_t> g_probeTypes;
int64_t g_fightFrames = 0;
bool g_probeDone = false;

uint32_t ParamWord(uint32_t offset) {
    uint32_t params = 0, v = 0;
    if (!Memory::TryRead32(battle::kBattleParamPtr, params) || params == 0 || !Memory::TryRead32(params + offset, v)) return 0;
    return v;
}

void OnTick(battle::Tick&) {
    if (g_probeDone || (ParamWord(0x180) & 1u) == 0) return;
    if (++g_fightFrames < kProbeFrame) return;
    g_probeDone = true;
    tables::GuestMemory& memory = detail::GameMemory();
    uint32_t stageMan = 0, stage = 0xFFFFFFFFu;
    if (Memory::TryRead32(kStageManPtr, stageMan) && stageMan != 0) Memory::TryRead32(stageMan + 4, stage);
    for (const uint32_t type : g_probeTypes) {
        const auto row = FindTypeRow(memory, type);
        if (!row) {
            std::fprintf(stderr, "[gimmick-probe] stage 0x%X type 0x%X: no row\n", stage, type);
            continue;
        }
        uint32_t words[kCallbacks] = {};
        for (uint32_t c = 0; c < kCallbacks; ++c) Memory::TryRead32(row->first + kCallbackOffset + 4 * c, words[c]);
        std::fprintf(stderr,
                     "[gimmick-probe] stage 0x%X type 0x%X: row 0x%08X (list %u) init 0x%08X exit 0x%08X update 0x%08X "
                     "draw 0x%08X\n",
                     stage, type, row->first, row->second, words[0], words[1], words[2], words[3]);
    }
    std::fflush(stderr);
}

}  // namespace

void ArmProbe() {
    const char* probe = std::getenv("OPGA_TEST_GIMMICK_PROBE");
    if (probe == nullptr || *probe == '\0') return;
    std::string text = probe;
    size_t at = 0;
    while (at <= text.size()) {
        const size_t comma = text.find(',', at);
        const std::string item = text.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
        char* end = nullptr;
        const unsigned long type = std::strtoul(item.c_str(), &end, 0);
        if (!item.empty() && end != nullptr && *end == '\0' && type > 0 && type < 0xFFFF) g_probeTypes.push_back(static_cast<uint32_t>(type));
        if (comma == std::string::npos) break;
        at = comma + 1;
    }
    if (g_probeTypes.empty()) return;
    const OwnerId owner = HookHub::RegisterOwner("runtime:gimmick-probe", Tier::Runtime);
    battle::tick.Subscribe(owner, &OnTick);
    std::fprintf(stderr, "[gimmick-probe] armed: %zu type(s) at fight frame %lld\n", g_probeTypes.size(),
                 static_cast<long long>(kProbeFrame));
}

namespace detail {

tables::GuestMemory& GameMemory() {
    static GameMemoryImpl memory;
    return memory;
}

uint32_t CallGame(uint32_t address, const CpuContext& caller) {
    return OpgaGuest::Call(caller, address);
}

}  // namespace detail

}  // namespace mods::stage_gimmicks
