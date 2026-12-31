// The game's AI log, restored for tests (OPGA_TRACE_AI=1; docs/mod-system-phase3.md step 8).
//
// DebugStub::CpuAILog 8007763C is a printf-style log whose body was compiled out of the retail DOL: it saves r3-r10
// (and f1-f8 when cr1 says so) and returns (8007763C-80077688), reads no global and calls nothing (Ghidra opga, phase 3
// step 8). The AI system calls it with "[AI] P%d cpu level %d" (0x802E6708) from AISystem::SetPlayerCpuLevel 8001FF84
// (at 8001FFC0; CharaAction::SetupFighter 80035F48 passes the battle's CPU level 0-3), "[AI] cpu level #2 %dP %d"
// (0x802E66E0) from AISystem::SetCpuLevel 8001F6B4 (at 8001F774), and AISystem's mode, create and destroy lines; stage
// gimmicks (800B3634 ..., Load 800B57C4), Update 800D54E0 / 800D6A1C, Exit 800D6BC0 and Init 800D6C14 call it too
// (full list: vault entities/battle-flow-and-hud "Battle points in the recompilation").
//
// With OPGA_TRACE_AI=1 the handler formats the call as the game would have printed it (the OSReport formatter: integer
// arguments r4-r10 then the stack, doubles f1-f8) and writes the line to stdout, then runs the game's stub. It is a
// wrap row of sites.toml bound as the Hook Hub's runtime tier, like the integrated changes (mods/integrated.h); without
// the switch it only passes the call on.
#include "hle/guest_printf.h"
#include "abi_bridge.h"
#include "memory.h"
#include "mods/hook_hub.h"
#include "mods/integrated.h"
#include "mods/sites.h"

#include <cstdlib>
#include <iostream>
#include <string>

OPGA_SITE(game_DebugStub__CpuAILog)  // 8007763C

namespace {

std::string ReadGuestString(uint32_t address) {
    if (address == 0) return "(null)";
    std::string text;
    for (uint32_t i = 0; i < 1024; ++i) {
        uint8_t byte = 0;
        if (!Memory::Contains(address + i, 1)) return text + "<invalid_guest_memory>";
        byte = Memory::Read8(address + i);
        if (byte == 0) break;
        text.push_back(static_cast<char>(byte));
    }
    return text;
}

void OpgaAiLog(CpuContext* cpu) {
    static const bool enabled = [] {
        const char* v = std::getenv("OPGA_TRACE_AI");
        return v != nullptr && v[0] == '1';
    }();
    if (enabled && cpu->gpr[3] != 0) {
        size_t gpr = 0, fpr = 0;
        auto next32 = [&]() -> uint32_t {
            if (gpr < 7) return cpu->gpr[4 + gpr++];
            const uint32_t at = cpu->gpr[1] + 8u + static_cast<uint32_t>((gpr++ - 7u) * 4u);
            return Memory::Contains(at, 4) ? Memory::Read32(at) : 0;
        };
        auto next64 = [&]() -> uint64_t {
            if (((gpr + 1u) & 1u) != 0) ++gpr;
            const uint64_t hi = next32();
            return (hi << 32) | next32();
        };
        auto nextDouble = [&]() -> double { return fpr < 8 ? cpu->fpr[1 + fpr++].d : 0.0; };
        size_t chars = 0;
        std::string line = RuntimeHle::FormatGuestPrintf(ReadGuestString(cpu->gpr[3]), chars, next32, next64, nextDouble,
                                                         [](uint32_t address) { return ReadGuestString(address); });
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) line.pop_back();
        std::cout << line << std::endl;
    }
    mods::HookHub::Next(mods::site::game_DebugStub__CpuAILog)(cpu);
}

}  // namespace

void mods::integrated::AttachAiLog() {
    HookHub::AttachRuntime(site::game_DebugStub__CpuAILog, &OpgaAiLog, "OpgaAiLog");
}
