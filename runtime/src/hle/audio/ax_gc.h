#pragma once

// GameCube AX DSP microcode HLE (Dolphin's AXUCode): command lists of 5 ms frames at 32 kHz, nine mix buses (main /
// AUX A / AUX B, each L R S), voices read from ARAM. The DSP mailbox in ax_mix.cpp hands a command list here when the
// running task's microcode is a GameCube AX one.

#include <cstdint>

namespace AxDspHle {

// True for the GameCube AX microcodes this HLE implements (by the task's IRAM hash, HashEctorGuest).
bool IsGameCubeAxUCode(uint32_t crc);

// Points the accelerator at aurora's ARAM or, with attach false, detaches it (voices then read silence).
void GcAxAttachAram(bool attach);

// Notes which slider (audio_categories.h) each playing voice belongs to, from the game's sound driver state. Guest
// thread, before each GcAxRunCommandList: the game may change that state while the worker mixes.
void GcAxClassifyVoices();

// Forgets the mix state between AX sessions.
void GcAxReset();

// Runs one command list (CMD_MORE continues into the next one). coeffs is the DSP coefficient ROM (dsp_coef.bin,
// 0x800 halfwords) or null for linear resampling.
// It runs on the mix worker (ax_mix.cpp) or, without one, on the guest thread.
void GcAxRunCommandList(uint32_t addr, uint16_t sizeWords, uint32_t ucodeCrc, const int16_t* coeffs);

} // namespace AxDspHle
