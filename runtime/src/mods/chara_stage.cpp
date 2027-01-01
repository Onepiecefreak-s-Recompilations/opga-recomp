// Per-character stage textures of extended fighters (runtime/include/mods/chara_stage.h; P190).
#include "mods/chara_stage.h"

#include "guest_abi/cpu_context.h"
#include "hle/opga/guest_call.h"
#include "memory.h"
#include "mods/chara_content.h"
#include "mods/hook_hub.h"
#include "mods/sites.h"
#include "mods/tables_layout.h"

#include <array>
#include <cstdio>
#include <string>

OPGA_SITE(game_StageUnpac__UnpackStageTextures)  // 8012ACCC

namespace mods::chara_stage {
namespace {

constexpr uint32_t kTexManGet = 0x802CC200;   // TexMan::Get(group, index) -> record (0x18 bytes; word 0 the pack)
constexpr uint32_t kStageGroup = 9;           // StageUnpac::Create 8012C3C4: TexMan::Open(9, 0x16)
constexpr uint32_t kPlayerSlot = 6;           // UnpackStageTextures: slot (i x entry +0x18) + 6 for player i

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

uint32_t SlotWord(const CpuContext& caller, uint32_t slot) {
    const uint32_t record = OpgaGuest::Call(caller, kTexManGet, {kStageGroup, slot});
    uint32_t word = 0;
    return record != 0 && Memory::TryRead32(record, word) ? word : 0;
}

void UnpackStageTexturesEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_StageUnpac__UnpackStageTextures);
    const tables::Layout* layout = tables::LinkedLayout();
    if (layout == nullptr || characters::Live().fighters.empty()) {
        next(cpu);
        return;
    }
    const CpuContext entry = *cpu;
    GuestMemory memory;
    std::array<uint32_t, 2> before{};
    std::string swapped;
    {
        characters::StageCodeSwap swap(characters::Live(), *layout, memory);
        if (swap.Swapped().empty()) {
            next(cpu);
            return;
        }
        for (const auto& [id, code] : swap.Swapped()) {
            char part[64];
            std::snprintf(part, sizeof(part), "%scharacter 0x%02X as %s", swapped.empty() ? "" : ", ", id, code.c_str());
            swapped += part;
        }
        for (uint32_t i = 0; i < before.size(); ++i) before[i] = SlotWord(entry, kPlayerSlot + i);
        next(cpu);
    }
    for (uint32_t i = 0; i < before.size(); ++i) {
        if (before[i] != 0 || SlotWord(entry, kPlayerSlot + i) == 0) continue;
        std::fprintf(stderr, "[mods] stage texture %u:%u loaded with %s\n", kStageGroup, kPlayerSlot + i, swapped.c_str());
    }
    std::fflush(stderr);
}

}  // namespace

void Attach() {
    HookHub::AttachRuntime(site::game_StageUnpac__UnpackStageTextures, &UnpackStageTexturesEntry, "OpgaChara_UnpackStageTextures");
}

}  // namespace mods::chara_stage
