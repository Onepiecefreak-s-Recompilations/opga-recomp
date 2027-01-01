// The guest backend of the costume points (mods/points/costume.h; docs/mod-system-phase6.md step 3): the owned bits
// through KSRecordQuery::GetCostumeFlags 80193574 and the unlock through PrjRecord::SetCostumeOwned 80075B5C, called
// through the dispatcher from the current guest call (the wraps of the extended record route an extended fighter's
// row), and the live mod save store. Kept out of costume.cpp so the host tests link the points without the guest.
#include "mods/points/costume.h"

#include "guest_abi/cpu_context.h"
#include "memory.h"
#include "mods/extended_record.h"
#include "mods/points/guest.h"
#include "mods/save_store.h"

namespace mods::points::costume {
namespace {

// KSRecordQuery::GetCostumeFlags(out, c): five words, 1 where bit k of the progress row byte +4 is set in record 0 or
// record 1; it selects record 0, then 1 (SelectRecord 8006EEF8), and leaves record 0 current, as the character select's
// calls do.
constexpr uint32_t kGetCostumeFlags = 0x80193574u;
// PrjRecord::SetCostumeOwned(c, index, owned): bit index of byte +4 of the current record's progress row; returns
// whether it was set; OnUnlock(1, c, index, 0) when it was not (kind 1 queues no notice).
constexpr uint32_t kSetCostumeOwned = 0x80075B5Cu;

// The current record exists (PrjRoot::Create made it): before that the game's accessors would read address 0.
bool RecordThere() {
    uint32_t record = 0;
    return Memory::TryRead32(extended_record::kCurrentRecord, record) && record != 0;
}

}  // namespace

costumes::Backend GuestBackend() {
    costumes::Backend backend;
    backend.recordBits = [](uint32_t fighter) -> std::optional<uint8_t> {
        CpuContext* cpu = TryGetCpuContext();
        if (cpu == nullptr || !RecordThere()) return std::nullopt;
        const uint32_t out = detail::ScratchBelow(*cpu, 0x20);
        for (uint32_t k = 0; k < costumes::kSlots; ++k) Memory::Write32(out + 4 * k, 0);
        detail::CallGuest(*cpu, kGetCostumeFlags, {out, fighter});
        uint8_t bits = 0;
        for (uint32_t k = 0; k < costumes::kSlots; ++k) {
            if (Memory::Read32(out + 4 * k) != 0) bits = static_cast<uint8_t>(bits | (1u << k));
        }
        return bits;
    };
    backend.setRecordOwned = [](uint32_t fighter, uint32_t index) -> std::optional<bool> {
        CpuContext* cpu = TryGetCpuContext();
        if (cpu == nullptr || !RecordThere()) return std::nullopt;
        return detail::CallGuest(*cpu, kSetCostumeOwned, {fighter, index, 1}) != 0;
    };
    backend.store = &save_store::Live();
    return backend;
}

}  // namespace mods::points::costume
