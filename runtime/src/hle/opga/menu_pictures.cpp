// The six character pictures of the Battle menu (KSBattleMenu), and the empty texture records it drew.
//
// 801B15A8 (open) and 801B07B8 (load) create texture group 3 with six records and start six file tasks
// (BUFF/char/<c>/sp_<c>.pac). Each task unpacks its file on a job thread, which calls the callback registered for
// entry type 0x2A, 801B0F30; that fills the next record. The menu then waits in 801B0D98 until the tasks are done and
// draws all six. It never checks the records: a job counts as done when its thread has ended, also when the thread
// found no entry, had no callback for it (jobs copy the callback table when they are created) or could not get memory.
// An empty record is then drawn every frame. On the console that reads the disc ID at address 0 as a texture header;
// here it gave the unmapped reads 0x474F5167 and 0x41460008 and an invalid texture per picture and frame, and the
// pictures were missing (player run 3828, STATUS I4).
//
// This module checks the records when the menu reports the pictures loaded. If one is empty it logs what the jobs saw
// and loads the pictures again through the game's own 801B15A8, up to kMaxReloads times in a row. The draw 801B0690 is
// skipped while a record is empty, so the menu works without the pictures if every reload fails.
//
// The seven functions are wrap sites of projects/opga/sites.toml (provider = "hub"); AttachMenuPictures binds the
// wrappers to them at boot as the Hook Hub's runtime tier (HookHub::AttachRuntime, mods/integrated.h), and each
// runs what lies under it (hook points on the site, then the game's function) through HookHub::Next.
//
// Switch: OPGA_HLE_MENU_PICTURES=0 runs the game's code alone.
// Test:   OPGA_TEST_PICTURE_FAULT=<n> drops the type 0x2A callback after the first picture, for the first n loads.
#include "abi_bridge.h"
#include "hle/opga/guest_call.h"
#include "hle/opga/opga_hle_switch.h"
#include "memory.h"
#include "mods/hook_hub.h"
#include "mods/integrated.h"
#include "mods/sites.h"
#include "mods/tables_layout.h"
#include "ppc_runtime.h"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

OPGA_SITE(game_KSBattleMenu__OpenPortraits)  // 801B15A8
OPGA_SITE(game_KSBattleMenu__LoadPortraits)  // 801B07B8
OPGA_SITE(game_KSBattleMenu__UpdateWaitPortraits)  // 801B0D98
OPGA_SITE(game_KSBattleMenu__DrawPortraits)  // 801B0690
OPGA_SITE(game_KSBattleMenu__UnpacPortrait)  // 801B0F30
OPGA_SITE(game_FsmArchive__SetExtTypeCallback)  // 80252638
OPGA_SITE(game_LibFile__CreateJob)  // 80253E9C

namespace {

// KSBattleMenu
constexpr uint32_t kUnpackCounter = 0x7FC;
constexpr uint32_t kAllLoaded = 0xC4C;
constexpr uint32_t kCancelled = 0xC50;
constexpr uint32_t kGoAhead = 0xC54;  // set by the menu's title animation; 801B15A8 clears it

constexpr uint32_t kPictures = 6;
constexpr uint32_t kGroup = 3;  // texture group 3: pointer to {records, ...} (texman.slots row 3, read through its copy)
constexpr uint32_t kRecordSize = 0x18;
constexpr uint32_t kPictureType = 0x2A;
constexpr uint32_t kCallbacks = 0x80356580;    // unpack callbacks by entry type
constexpr uint32_t kJobCallbacks = 0x37C;      // a job's copy of that table
constexpr unsigned kMaxReloads = 3;

struct Job { uint32_t data, magic, callback; };
std::array<Job, kPictures> g_jobs{};  // the jobs created since the load began
unsigned g_jobCount = 0;
bool g_loading = false;
uint32_t g_clearedBy = 0;  // who removed the 0x2A callback during the load
unsigned g_reloads = 0;    // reloads in a row
unsigned g_loads = 0;

bool Enabled() {
    static const bool enabled = OpgaHleEnabled("OPGA_HLE_MENU_PICTURES");
    return enabled;
}

uint32_t R(uint32_t address) { return Memory::Read32(address); }

// Bit i = record i has no texture. 0x3F when the group does not exist.
unsigned EmptyRecords() {
    const uint32_t group = R(mods::tables::TexManSlot(kGroup));
    const uint32_t records = group != 0 ? R(group) : 0;
    unsigned empty = 0;
    for (uint32_t i = 0; i < kPictures; ++i) {
        if (records == 0 || R(records + kRecordSize * i) == 0) empty |= 1u << i;
    }
    return empty;
}

void BeginLoad() {
    g_jobCount = 0;
    g_clearedBy = 0;
    g_loading = true;
    ++g_loads;
}

void LogFailure(uint32_t menu, unsigned empty) {
    std::fprintf(stderr, "[opga] menu pictures: empty records 0x%02X after load %u, %u unpacked, %u jobs, 0x2A cleared by 0x%08X, %s\n", empty,
                 g_loads, R(menu + kUnpackCounter), g_jobCount, g_clearedBy,
                 !Enabled() ? "module off" : g_reloads < kMaxReloads ? "loading them again" : "leaving them out");
    for (unsigned i = 0; i < g_jobCount && i < g_jobs.size(); ++i) {
        const Job& job = g_jobs[i];
        std::fprintf(stderr, "[opga] menu pictures:   job %u data=0x%08X magic=0x%08X callback=0x%08X\n", i, job.data, job.magic, job.callback);
    }
}

} // namespace

// 801B15A8(menu): the Battle submenu opens; loads six new pictures.
extern "C" void OpgaPictures_Open(CpuContext* ctx) {
    BeginLoad();
    mods::HookHub::Next(mods::site::game_KSBattleMenu__OpenPortraits)(ctx);
}

// 801B07B8(menu): the same load when the menu is shown again; does nothing new when the pictures are there.
extern "C" void OpgaPictures_Load(CpuContext* ctx) {
    if (R(ctx->gpr[3] + kAllLoaded) == 0) BeginLoad();
    mods::HookHub::Next(mods::site::game_KSBattleMenu__LoadPortraits)(ctx);
}

// 801B0D98(menu): once per update until all six file tasks are done.
extern "C" void OpgaPictures_Wait(CpuContext* ctx) {
    const uint32_t menu = ctx->gpr[3];
    mods::HookHub::Next(mods::site::game_KSBattleMenu__UpdateWaitPortraits)(ctx);
    if (!g_loading || R(menu + kAllLoaded) == 0) return;
    g_loading = false;
    const unsigned empty = EmptyRecords();
    if (empty == 0) {
        g_reloads = 0;
        return;
    }
    LogFailure(menu, empty);
    if (!Enabled() || g_reloads >= kMaxReloads) {
        g_reloads = 0;  // the next time the menu opens starts afresh
        return;
    }
    ++g_reloads;
    const uint32_t goAhead = R(menu + kGoAhead);
    OpgaGuest::Call(*ctx, 0x801B15A8, {menu});  // through OpgaPictures_Open
    Memory::Write32(menu + kAllLoaded, 0);
    Memory::Write32(menu + kGoAhead, goAhead);
}

// 801B0690(menu): draws the pictures unless the load was cancelled.
extern "C" void OpgaPictures_Draw(CpuContext* ctx) {
    const uint32_t menu = ctx->gpr[3];
    if (Enabled() && R(menu + kCancelled) == 0 && R(menu + kAllLoaded) != 0 && EmptyRecords() != 0) return;
    mods::HookHub::Next(mods::site::game_KSBattleMenu__DrawPortraits)(ctx);
}

// 801B0F30(entry, menu): unpack one picture into the next record.
extern "C" void OpgaPictures_Unpack(CpuContext* ctx) {
    mods::HookHub::Next(mods::site::game_KSBattleMenu__UnpacPortrait)(ctx);
    static const unsigned faults = [] { const char* v = std::getenv("OPGA_TEST_PICTURE_FAULT"); return v ? static_cast<unsigned>(std::atoi(v)) : 0u; }();
    if (g_loads <= faults) Memory::Write32(kCallbacks + 4 * kPictureType, 0);
}

// 80252638(type, function, argument): register an unpack callback.
extern "C" void OpgaPictures_SetCallback(CpuContext* ctx) {
    if (g_loading && ctx->gpr[3] == kPictureType && ctx->gpr[4] == 0) g_clearedBy = ctx->lr;
    mods::HookHub::Next(mods::site::game_FsmArchive__SetExtTypeCallback)(ctx);
}

// 80253E9C(data): create an unpack job; returns it.
extern "C" void OpgaPictures_CreateJob(CpuContext* ctx) {
    const uint32_t data = ctx->gpr[3];
    mods::HookHub::Next(mods::site::game_LibFile__CreateJob)(ctx);
    if (!g_loading) return;
    const uint32_t job = ctx->gpr[3];
    if (g_jobCount < g_jobs.size()) {
        g_jobs[g_jobCount] = {data, data != 0 ? R(data + 8) : 0, job != 0 ? R(job + kJobCallbacks + 4 * kPictureType) : 0};
    }
    ++g_jobCount;
}

void mods::integrated::AttachMenuPictures() {
    HookHub::AttachRuntime(site::game_KSBattleMenu__OpenPortraits, &OpgaPictures_Open, "OpgaPictures_Open");
    HookHub::AttachRuntime(site::game_KSBattleMenu__LoadPortraits, &OpgaPictures_Load, "OpgaPictures_Load");
    HookHub::AttachRuntime(site::game_KSBattleMenu__UpdateWaitPortraits, &OpgaPictures_Wait, "OpgaPictures_Wait");
    HookHub::AttachRuntime(site::game_KSBattleMenu__DrawPortraits, &OpgaPictures_Draw, "OpgaPictures_Draw");
    HookHub::AttachRuntime(site::game_KSBattleMenu__UnpacPortrait, &OpgaPictures_Unpack, "OpgaPictures_Unpack");
    HookHub::AttachRuntime(site::game_FsmArchive__SetExtTypeCallback, &OpgaPictures_SetCallback, "OpgaPictures_SetCallback");
    HookHub::AttachRuntime(site::game_LibFile__CreateJob, &OpgaPictures_CreateJob, "OpgaPictures_CreateJob");
}
