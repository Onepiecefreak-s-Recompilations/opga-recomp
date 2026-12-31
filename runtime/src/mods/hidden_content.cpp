// The runtime side of hidden content (mods/content_remove.h): the owner "runtime:hidden-content" on the list points
// menu.top and menu.grand_battle, and the test probe of the two lists' cursors.
#include "mods/content_remove.h"

#include "memory.h"
#include "mods/hook_hub.h"
#include "mods/menu_entries.h"
#include "mods/points/menu.h"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace mods::content {
namespace {

std::vector<std::string> IdsOf(const std::vector<HiddenEntry>& hidden, const char* point) {
    std::vector<std::string> ids;
    for (const HiddenEntry& entry : hidden) {
        if (entry.point == point) ids.push_back(entry.id);
    }
    return ids;
}

template <typename Ctx>
void Hide(ListPoint<Ctx, uint32_t>& point, OwnerId owner, std::vector<std::string> ids) {
    if (ids.empty()) return;
    point.Subscribe(owner, [ids = std::move(ids)](Ctx&, typename ListPoint<Ctx, uint32_t>::Edit& edit) {
        for (const std::string& id : ids) {
            if (edit.Contains(id)) edit.Remove(id);
        }
    });
}

// The list struct of 0xB8 bytes (vault menu-framework): +0x2C items, +0x70 selected, +0x7C count. The main menu's is
// at work +0x4F68 with its items at +0x4940, the Grand Battle menu's at +0x2E38 with its items at +0xEA4.
constexpr uint32_t kListItems = 0x2C, kListSelected = 0x70, kListCount = 0x7C;
constexpr uint32_t kTopItemsBeforeList = 0x4F68 - 0x4940, kBattleItemsBeforeList = 0x2E38 - 0xEA4;
// The help text tables (0x14 per slot, word 0 = picture + 1): main menu work +0x4B98, Grand Battle work +0x87C.
constexpr uint32_t kTopHelpBeforeList = 0x4F68 - 0x4B98, kBattleHelpBeforeList = 0x2E38 - 0x87C;
constexpr uint32_t kCurrentRecord = 0x803F85F0;  // PrjRecord::GetCurrent 80076ED0: lwz r3,-0x77B0(r13)

std::string Hex(uint32_t address, uint32_t size) {
    std::string text;
    char byte[3];
    for (uint32_t i = 0; i < size; ++i) {
        std::snprintf(byte, sizeof(byte), "%02X", Memory::Read8(address + i));
        text += byte;
    }
    return text;
}

}  // namespace

void SubscribeHiddenEntries(const std::vector<HiddenEntry>& hidden) {
    if (hidden.empty()) return;
    const OwnerId owner = HookHub::RegisterOwner(kHiddenContentOwner, Tier::Runtime);
    Hide(points::menu::top, owner, IdsOf(hidden, menu_entries::TopList().point));
    Hide(points::menu::grandBattle, owner, IdsOf(hidden, menu_entries::GrandBattleList().point));
}

void SubscribeMenuProbe() {
    const char* probe = std::getenv("OPGA_TEST_MENU_PROBE");
    if (probe == nullptr || probe[0] != '1') return;
    const OwnerId owner = HookHub::RegisterOwner("runtime:menu-probe", Tier::Runtime);
    points::menu::update.Subscribe(owner, [](points::menu::Update& update) {
        static uint32_t lastList = 0, lastSlot = UINT32_MAX;
        if (update.screen != points::menu::Screen::SecondList || update.work == 0) return;
        const uint32_t list = update.work, items = Memory::Read32(list + kListItems);
        const menu_entries::MenuList* menu = items == list - kTopItemsBeforeList      ? &menu_entries::TopList()
                                             : items == list - kBattleItemsBeforeList ? &menu_entries::GrandBattleList()
                                                                                      : nullptr;
        if (menu == nullptr || Memory::Read32(list + kListCount) != menu->Count()) return;
        const uint32_t slot = Memory::Read32(list + kListSelected);
        if (list == lastList && slot == lastSlot) return;
        lastList = list;
        lastSlot = slot;
        if (slot >= menu->Count()) return;
        const uint32_t item = items + 0x2C * slot, record = Memory::Read32(kCurrentRecord);
        const bool top = menu == &menu_entries::TopList();
        const uint32_t help = Memory::Read32(list - (top ? kTopHelpBeforeList : kBattleHelpBeforeList) + 0x14 * slot);
        const std::string recordText = record != 0 && Memory::Contains(record + 0x15D8, 0x58)
                                           ? "+0x15D8 " + Hex(record + 0x15D8, 0x28) + " +0x1600 " + Hex(record + 0x1600, 0x30)
                                           : std::string("none");
        std::fprintf(stderr, "[mods] menu probe %s slot %u id %s state %u help %u record %s\n", menu->point, slot,
                     menu->Id(Memory::Read32(item)).c_str(), Memory::Read32(item + 8), help, recordText.c_str());
        std::fflush(stderr);
    });
}

}  // namespace mods::content
