#pragma once

// DSP HLE: the DSP mailbox and task list of the Dolphin SDK's DSP library, with the GameCube AX microcode (ax_gc.cpp)
// behind it. Every entry point runs on the guest thread; command lists are mixed on a worker thread.

#include <cstdint>

struct CpuContext;

namespace AxDspHle {

void Init();
void Stop();

uint32_t AddTask(uint32_t taskPtr);
void SendMailToDSP(uint32_t mail);
uint32_t CheckMailToDSP();
uint32_t CheckMailFromDSP();
uint32_t ReadMailFromDSP();
uint32_t AssertTask(uint32_t taskPtr);
void ServiceDeferredCallbacks();

// The mix worker. Join before reading anything the mix writes (output buffer, parameter blocks, AUX buffers); shut it
// down before guest memory is unmapped.
void JoinMixWorker();
bool MixWorkerBusy();
void ShutdownMixWorker();
void SetMixWorkerEnabled(bool enabled);

}
