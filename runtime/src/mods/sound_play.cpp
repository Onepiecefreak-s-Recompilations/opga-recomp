// The guest side of the sound service (mods/sound_service.h Player): LsStream::Play 80232FC0 and Sound::Play 80231A20
// called through the dispatcher from the current guest call (the frame point's adapter on the game fiber; vault
// references/musyx-banks "Sound::Play contract": the same thread and context as the game's own task-update calls).
#include "mods/sound_service.h"

#include "guest_abi/cpu_context.h"
#include "memory.h"
#include "mods/points/guest.h"

namespace mods::sound {
namespace {

constexpr uint32_t kLsStreamPlay = 0x80232FC0;
constexpr uint32_t kSoundPlay = 0x80231A20;
constexpr uint32_t kLsStreamManager = 0x803F8BF0;  // *: the LsStream manager; +0xC0: the six slots' work pointers
constexpr uint32_t kSlots = 6;

}  // namespace

void InstallGuestPlayer() {
    Player player;
    player.lsStreamPlay = [](uint32_t id, uint32_t channels, int32_t rate) -> uint32_t {
        CpuContext* cpu = TryGetCpuContext();
        if (cpu == nullptr) return 0;
        return points::detail::CallGuest(*cpu, kLsStreamPlay, {id, channels, static_cast<uint32_t>(rate)});
    };
    player.soundPlay = [](uint32_t id, uint32_t handle[3]) -> uint32_t {
        CpuContext* cpu = TryGetCpuContext();
        if (cpu == nullptr) return 0;
        // The handle {id, slot, voice} in the scratch gap below the caller's frame (one call).
        const uint32_t scratch = points::detail::ScratchBelow(*cpu, 16);
        for (uint32_t i = 0; i < 3; ++i) Memory::Write32(scratch + 4 * i, 0);
        const uint32_t ok = points::detail::CallGuest(*cpu, kSoundPlay, {scratch, id});
        for (uint32_t i = 0; i < 3; ++i) handle[i] = Memory::Read32(scratch + 4 * i);
        return ok;
    };
    player.slotIndex = [](uint32_t slot) -> int32_t {
        uint32_t manager = 0;
        if (!Memory::TryRead32(kLsStreamManager, manager) || manager == 0) return -1;
        for (uint32_t i = 0; i < kSlots; ++i) {
            uint32_t work = 0;
            if (Memory::TryRead32(manager + 0xC0 + 4 * i, work) && work == slot) return static_cast<int32_t>(i);
        }
        return -1;
    };
    Live().SetPlayer(std::move(player));
}

}  // namespace mods::sound
