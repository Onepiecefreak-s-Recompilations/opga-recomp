// Group card (mods/points/card.h): the card task points on MemoryCard::Create 8007C488 and MemoryCard::UpdateFlow
// 8007BB60, the card window's draw 801D5D10, and card.follow_up on the boot load's finish state 8016E938.
#include "mods/points/card.h"

#include "memory.h"
#include "mods/points/guest.h"
#include "mods/points/points.h"
#include "mods/sites.h"
#include "runtime_log.h"

OPGA_SITE(game_MemoryCard__Create)      // 8007C488
OPGA_SITE(game_MemoryCard__UpdateFlow)  // 8007BB60
OPGA_SITE(game_KSAutoLoad__StateFinish)  // 8016E938
OPGA_SITE(game_ConfirmMessage__Draw)    // 801D5D10

namespace mods::points::card {

EventPoint<TaskStart> taskStart("card.task.start");
PhasedFilterPoint<TaskUpdate> taskUpdate("card.task.update");
PhasedFilterPoint<Window> window("card.window");

namespace {

constexpr uint32_t kCardCreate = 0x8007C488;
// KSAutoLoad work
constexpr uint32_t kAutoCounter = 0x04;
constexpr uint32_t kAutoCardTask = 0x08;
constexpr uint32_t kAutoState = 0x0C;
constexpr uint32_t kStateWaitCardTask = 0x8016E984;
// PrjRecord
constexpr uint32_t kCurrentRecord = 0x803F85F0;  // r13-0x77B0
constexpr uint32_t kRecordSize = 0x2218;         // first word of a valid record
constexpr uint32_t kSaveMode = 3;

struct FollowUpState {
    bool pending = false;
    uint32_t mode = 0;
    const char* requester = "";
    uint32_t framesWaited = 0;
    bool starting = false;  // the 8007C488 call of the follow-up is running
};
FollowUpState g_followUp;

void CreateAdapter(CpuContext* cpu) {
    const uint32_t mode = cpu->gpr[3];
    Sites::Base(site::game_MemoryCard__Create)(cpu);
    TaskStart ctx{cpu, mode, cpu->gpr[3], g_followUp.starting};
    taskStart.Fire(ctx);
}

void UpdateFlowAdapter(CpuContext* cpu) {
    TaskUpdate ctx{cpu, cpu->gpr[3]};
    taskUpdate.Run(ctx, [cpu](TaskUpdate&) { Sites::Base(site::game_MemoryCard__UpdateFlow)(cpu); });
}

// KSAutoLoad::StateFinish 8016E938(work): six frames after the card task was killed it refreshes the compare copy and
// ends. The first frame of this state runs as usual, so the killed task is gone before the follow-up starts.
void StateFinishAdapter(CpuContext* cpu) {
    const uint32_t work = cpu->gpr[3];
    FollowUpState& f = g_followUp;
    if (!f.pending) f.framesWaited = 0;
    if (f.pending && work != 0 && ++f.framesWaited >= 2 && Memory::Read32(work + kAutoCardTask) == 0) {
        f.pending = false;
        f.framesWaited = 0;
        const uint32_t record = Memory::Read32(kCurrentRecord);
        if (f.mode != kSaveMode || (record != 0 && Memory::Read32(record) == kRecordSize)) {
            f.starting = true;
            const uint32_t task = detail::CallGuest(*cpu, kCardCreate, {f.mode});
            f.starting = false;
            if (task != 0) {
                Memory::Write32(work + kAutoCardTask, task);
                Memory::Write32(work + kAutoCounter, 0);
                Memory::Write32(work + kAutoState, kStateWaitCardTask);
                return;
            }
            RT_LOG(RT_TAG_HLE) << f.requester << ": the save task could not be created" << std::endl;
        } else {
            RT_LOGF(RT_TAG_HLE, "%s: no save created, the current record 0x%08X is not valid\n", f.requester, record);
        }
    }
    Sites::Base(site::game_KSAutoLoad__StateFinish)(cpu);
}

void DrawAdapter(CpuContext* cpu) {
    Window ctx{cpu, cpu->gpr[3]};
    window.Run(ctx, [cpu](Window&) { Sites::Base(site::game_ConfirmMessage__Draw)(cpu); });
}

}  // namespace

void FollowUp(uint32_t mode, const char* requester) {
    g_followUp.pending = true;
    g_followUp.mode = mode;
    g_followUp.requester = requester != nullptr ? requester : "card.follow_up";
}

void CancelFollowUp() { g_followUp.pending = false; }

bool FollowUpPending() { return g_followUp.pending; }

}  // namespace mods::points::card

void mods::points::BindCard() {
    HookHub::BindSite(site::game_MemoryCard__Create, &card::CreateAdapter, "card.task.start@8007C488",
                      {&card::taskStart});
    HookHub::BindSite(site::game_MemoryCard__UpdateFlow, &card::UpdateFlowAdapter, "card.task.update@8007BB60",
                      {&card::taskUpdate});
    // The boot load's finish state has no point of its own: its adapter carries out card.follow_up for the
    // subscribers of the card task points.
    HookHub::BindSite(site::game_KSAutoLoad__StateFinish, &card::StateFinishAdapter, "card.follow_up@8016E938",
                      {&card::taskStart, &card::taskUpdate});
    HookHub::BindSite(site::game_ConfirmMessage__Draw, &card::DrawAdapter, "card.window@801D5D10", {&card::window});
}
