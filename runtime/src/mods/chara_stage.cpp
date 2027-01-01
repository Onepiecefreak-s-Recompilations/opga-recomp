// Per-character stage textures of extended fighters (runtime/include/mods/chara_stage.h; P190, P194).
#include "mods/chara_stage.h"

#include "guest_abi/cpu_context.h"
#include "hle/opga/guest_call.h"
#include "memory.h"
#include "mods/chara_content.h"
#include "mods/chara_stage_flag.h"
#include "mods/hook_hub.h"
#include "mods/mod_ram.h"
#include "mods/sites.h"
#include "mods/tables_layout.h"

#include <../lib/gfx/png_io.hpp>

#include <array>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <string>
#include <vector>

OPGA_SITE(game_StageUnpac__UnpackStageTextures)  // 8012ACCC

namespace mods::chara_stage {
namespace {

constexpr uint32_t kTexManGet = 0x802CC200;   // TexMan::Get(group, index) -> record (0x18 bytes; word 0 the entry)
constexpr uint32_t kStageGroup = 9;           // StageUnpac::Create 8012C3C4: TexMan::Open(9, 0x16)
constexpr uint32_t kPlayerSlot = 6;           // UnpackStageTextures: slot (i x entry +0x18) + 6 for player i
constexpr uint32_t kGetPlayerCharacter = 0x8005A460;  // BattleParam::GetPlayerCharacter(player) -> fighter id (8012AD58)
constexpr uint32_t kEntryKey = 0x10, kEntryCount = 0x18;  // pack entry: key word 2 (1: per character), textures per player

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

uint32_t SlotRecord(const CpuContext& caller, uint32_t slot) { return OpgaGuest::Call(caller, kTexManGet, {kStageGroup, slot}); }

uint32_t SlotWord(const CpuContext& caller, uint32_t slot) {
    const uint32_t record = SlotRecord(caller, slot);
    uint32_t word = 0;
    return record != 0 && Memory::TryRead32(record, word) ? word : 0;
}

// P194: the flag of an added fighter with files.stage_flag, once per fighter (the block stays in mod RAM for the run).
struct Flag {
    bool tried = false;
    uint32_t block = 0;
    FlagTexture texture;
};
std::map<uint32_t, Flag>& Flags() {
    static std::map<uint32_t, Flag> flags;
    return flags;
}

const Flag* FlagOf(const characters::Fighter& fighter) {
    Flag& flag = Flags()[fighter.content.id];
    if (flag.tried) return flag.block != 0 ? &flag : nullptr;
    flag.tried = true;
    const characters::Content& content = fighter.content;
    std::string why;
    std::optional<FlagTexture> texture;
    std::ifstream stream(content.stageFlag, std::ios::binary);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
    if (bytes.size() >= 4 && bytes[0] == 0x89 && bytes[1] == 'P') {
        const auto png = aurora::gfx::png::load_png_file(content.stageFlag);
        if (png && png->width != 0 && png->height != 0 && png->data.size() == static_cast<size_t>(png->width) * png->height * 4) {
            stage_pages::Image image;
            image.width = png->width;
            image.height = png->height;
            image.rgba.assign(png->data.data(), png->data.data() + png->data.size());
            texture = FlagFromRgba(image);
        } else {
            why = "the PNG could not be read";
        }
    } else {
        texture = FlagFromTpl(bytes, why);
    }
    if (!texture) {
        std::fprintf(stderr, "[mods] stage flag of %s: %s: %s; the base's flag stays\n", content.stringId.c_str(),
                     content.stageFlagWritten.c_str(), why.c_str());
        return nullptr;
    }
    const std::vector<uint8_t> probe = FlagBlock(*texture, 0);
    const uint32_t block = modram::AllocateQuiet(static_cast<uint32_t>(probe.size()), "runtime:characters",
                                                 "stage flag of " + content.stringId, 32);
    if (block == 0) return nullptr;
    const std::vector<uint8_t> bytesAt = FlagBlock(*texture, block);
    for (size_t i = 0; i < bytesAt.size(); ++i) Memory::Write8(block + static_cast<uint32_t>(i), bytesAt[i]);
    flag.block = block;
    flag.texture = std::move(*texture);
    return &flag;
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
    const uint32_t chunk = entry.gpr[3];
    uint32_t key = 0, count = 0;
    Memory::TryRead32(chunk + kEntryKey, key);
    Memory::TryRead32(chunk + kEntryCount, count);
    const uint32_t step = key == 1 && count >= 1 ? count : 1;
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
        for (uint32_t i = 0; i < before.size(); ++i) before[i] = SlotWord(entry, kPlayerSlot + i * step);
        next(cpu);
    }
    for (uint32_t i = 0; i < before.size(); ++i) {
        const uint32_t slot = kPlayerSlot + i * step;
        if (before[i] != 0 || SlotWord(entry, slot) == 0) continue;
        std::fprintf(stderr, "[mods] stage texture %u:%u loaded with %s\n", kStageGroup, slot, swapped.c_str());
        // P194: the slot now holds the base's flag; a fighter with files.stage_flag gets its own entry in word 0.
        const uint32_t id = OpgaGuest::Call(entry, kGetPlayerCharacter, {i});
        const characters::Fighter* fighter = characters::Live().Find(id);
        if (fighter == nullptr || fighter->content.stageFlag.empty()) continue;
        const Flag* flag = FlagOf(*fighter);
        const uint32_t record = SlotRecord(entry, slot);
        if (flag == nullptr || record == 0 || !ApplyFlag(memory, record, flag->block, flag->texture)) continue;
        std::fprintf(stderr, "[mods] stage flag %u:%u (P%u) of %s: %s, %u x %u format %u, entry 0x%08X\n", kStageGroup, slot, i + 1,
                     fighter->content.stringId.c_str(), fighter->content.stageFlagWritten.c_str(), flag->texture.width,
                     flag->texture.height, flag->texture.format, flag->block);
    }
    std::fflush(stderr);
}

}  // namespace

void Attach() {
    HookHub::AttachRuntime(site::game_StageUnpac__UnpackStageTextures, &UnpackStageTexturesEntry, "OpgaChara_UnpackStageTextures");
}

}  // namespace mods::chara_stage
