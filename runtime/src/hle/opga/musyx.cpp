// GOQEAF's sound driver (MusyX-style "sal" layer over the GameCube AX DSP microcode, hash 0x4e8a8b21).
//
// salInitDsp 8024F384 fills its DSP task (0x8038F1A0), runs DSPInit and DSPAddTask, clears its "DSP init done" flag
// (r13-0x7008), re-enables interrupts (8024F530) and spins on that flag (lwz -0x7008(r13) at 8024F418, beq back at
// 8024F420) until the task's init callback 8024F1F4 sets it; then it disables interrupts again (8024F568) and returns 1.
// On hardware the DSP's init mail arrives during that spin and __DSPHandler calls the init callback. The translated
// spin has no point where the runtime could deliver it, and a callback delivered inside DSPAddTask would be undone by
// the clear that follows, so this override runs the same steps and delivers the init callback where the interrupt
// would land: after the clear, with interrupts enabled.
#include "hle_stubs.h"
#include "guest_function_imports.h"
#include "memory.h"
#include "ppc_runtime.h"
#include "runtime_log.h"

#include <cstdint>

extern "C" void DSPInit_8015d444();
extern "C" uint32_t DSPAddTask_8015d50c(uint32_t task_ptr);

namespace {

constexpr uint32_t kR13 = 0x803FFDA0u;
constexpr uint32_t kSalDspTask = 0x8038F1A0u;         // DSPTaskInfo (stores at 8038F1A4..8038F1D4)
constexpr uint32_t kSalDspIramImage = 0x80354840u;    // the AX microcode image, hash 0x4e8a8b21 over 0x19E0 bytes
constexpr uint32_t kSalDspIramLength = kR13 - 0x78A8u;  // u16 in sdata
constexpr uint32_t kSalDspDram = 0x8038F200u;
constexpr uint32_t kSalDspDramLength = 0x2000u;
constexpr uint16_t kSalDspInitVector = 0x10u;
constexpr uint16_t kSalDspResumeVector = 0x30u;
constexpr uint32_t kSalDspInitCallback = 0x8024F1F4u;    // stw 1 to r13-0x7018 and r13-0x7008
constexpr uint32_t kSalDspResumeCallback = 0x8024F204u;  // marks the DSP ready, runs a pending synth frame
constexpr uint32_t kSalDspInitDone = kR13 - 0x7008u;

} // namespace

extern "C" void salInitDsp_HLE_8024f384(CpuContext* ctx)
{
    const uint32_t task = kSalDspTask;
    Memory::Write32(task + 0x04u, 0);  // priority
    Memory::Write32(task + 0x0Cu, kSalDspIramImage);
    Memory::Write32(task + 0x10u, Memory::Read16(kSalDspIramLength));
    Memory::Write32(task + 0x14u, 0);
    Memory::Write32(task + 0x18u, kSalDspDram);
    Memory::Write32(task + 0x1Cu, kSalDspDramLength);
    Memory::Write32(task + 0x20u, 0);
    Memory::Write16(task + 0x24u, kSalDspInitVector);
    Memory::Write16(task + 0x26u, kSalDspResumeVector);
    Memory::Write32(task + 0x28u, kSalDspInitCallback);
    Memory::Write32(task + 0x2Cu, kSalDspResumeCallback);
    Memory::Write32(task + 0x30u, 0);
    Memory::Write32(task + 0x34u, 0);

    DSPInit_8015d444();
    DSPAddTask_8015d50c(task);
    Memory::Write32(kSalDspInitDone, 0);
    MKW_GUEST_FUNC(8024F530)(ctx);  // hwEnableIrq: OSRestoreInterrupts once the nesting count reaches 0

    // The DSP's init mail: __DSPHandler calls the running task's init callback.
    MKW_GUEST_FUNC(8024F1F4)(ctx);
    if (Memory::Read32(kSalDspInitDone) == 0) {
        RT_LOG(RT_TAG_AUDIO) << "salInitDsp: the DSP init callback did not set r13-0x7008" << std::endl;
    }

    MKW_GUEST_FUNC(8024F568)(ctx);  // hwDisableIrq
    ctx->gpr[3] = 1;
    RT_LOG(RT_TAG_AUDIO) << "salInitDsp_HLE_8024f384: DSP task 0x8038F1A0 booted, init callback delivered" << std::endl;
}
OPGA_PLATFORM(0x8024F384, salInitDsp_HLE_8024f384);
