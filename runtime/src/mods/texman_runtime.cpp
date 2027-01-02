// The runtime tier of TexMan::Get (mods/texman_runtime.h): one hub handler that asks the runtime modules in order.
#include "mods/texman_runtime.h"

#include "mods/hook_hub.h"
#include "mods/sites.h"

#include <cstdint>
#include <vector>

OPGA_SITE(game_TexMan__Get)  // 802CC200

namespace mods::texman_runtime {
namespace {

const CpuContext* g_cpu = nullptr;  // the game thread's call being answered

std::vector<Handler>& Handlers() {
    static std::vector<Handler> handlers;
    return handlers;
}

void TexManGetEntry(CpuContext* cpu) {
    const SiteEntry next = HookHub::Next(site::game_TexMan__Get);
    const int32_t group = static_cast<int16_t>(cpu->gpr[3]), index = static_cast<int16_t>(cpu->gpr[4]);
    g_cpu = cpu;
    for (const Handler handler : Handlers()) {
        if (const uint32_t record = handler(group, index, cpu->lr); record != 0) {
            g_cpu = nullptr;
            cpu->gpr[3] = record;
            return;
        }
    }
    g_cpu = nullptr;
    next(cpu);
}

}  // namespace

const CpuContext* CurrentCpu() { return g_cpu; }

void Add(Handler handler, const char* /*name*/) {
    if (Handlers().empty()) {
        HookHub::AttachRuntime(site::game_TexMan__Get, &TexManGetEntry,
                               "runtime:texman (stage pages, command chart, costume picker, chara pages, support pages)");
    }
    Handlers().push_back(handler);
}

}  // namespace mods::texman_runtime
