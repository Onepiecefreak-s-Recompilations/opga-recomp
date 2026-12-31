#pragma once
#include "memory.h"
#include "ppc_runtime.h"
#include "system_bridge.h"
#include "runtime_log.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <sstream>
#include <tuple>
#include <type_traits>
#include <vector>

#include "guest_abi/dispatch.h"

void InitializePersistentCpuContext();

std::optional<TranslatedFunctionInfo> FindNearestTranslatedFunction(uint32_t address);
// Look up a registered function by host (native) address.
// This enables stack trace symbolication for translated functions.
std::optional<TranslatedFunctionInfo> FindTranslatedFunctionByHostAddress(uintptr_t hostAddr);

// For the site layer (runtime/src/mods/sites_registry.cpp): the base translation at an address, or null, and the
// address of every FunctionKind::Native registration.
void (*FindBaseTranslation(uint32_t address))(CpuContext*);
std::vector<uint32_t> NativeRegistrationAddresses();

// The argument marshalling of a typed provider (OPGA_PLATFORM, mods/site_adapter.h): its arguments come from r3..r10
// (then the caller's stack, sp + 8 on) and f1..f13, its result goes to r3 or f1.
template <typename Signature>
struct AbiCall;

template <typename Ret, typename... Args>
struct AbiCall<Ret(Args...)> {
    using TargetFn = Ret (*)(Args...);

    static std::tuple<Args...> BuildArgs(CpuContext* cpu) {
        size_t gprIndex = 0;
        size_t fprIndex = 0;
        return std::tuple<Args...>{LoadArgument<Args>(cpu, gprIndex, fprIndex)...};
    }

    template <typename T>
    static std::remove_reference_t<T> LoadArgument(CpuContext* cpu, size_t& gprIndex, size_t& fprIndex) {
        using CleanT = std::remove_reference_t<T>;
        if constexpr (std::is_floating_point_v<CleanT>) {
            if (fprIndex >= 13) {
                throw std::out_of_range("FPR argument overflow");
            }
            return static_cast<CleanT>(cpu->fpr[1 + fprIndex++].d);
        } else {
            if (gprIndex >= 8) {
                size_t stackArgIndex = gprIndex - 8;
                uint32_t sp = cpu->gpr[1];
                uint32_t argAddr = sp + 8 + static_cast<uint32_t>(stackArgIndex * 4);
                gprIndex++;
                try {
                    return static_cast<CleanT>(Memory::Read32(argAddr));
                } catch (const Memory::AccessViolation&) {
                    RT_LOG(RT_TAG_RUNTIME) << "Stack parameter read failed at 0x" << std::hex << argAddr
                              << " (SP=0x" << sp << ", argIndex=" << std::dec << (gprIndex - 1) << ")" << std::endl;
                    throw;
                }
            }
            return static_cast<CleanT>(cpu->gpr[3 + gprIndex++]);
        }
    }

    static void InvokeCpu(TargetFn target, CpuContext* cpu) {
        auto args = BuildArgs(cpu);
        if constexpr (std::is_void_v<Ret>) {
            std::apply(target, args);
        } else {
            auto result = std::apply(target, args);
            if constexpr (std::is_floating_point_v<Ret>) {
                cpu->fpr[1].d = static_cast<double>(result);
            } else {
                cpu->gpr[3] = static_cast<uint32_t>(result);
            }
        }
    }
};

// OPUA diagnostics (runtime/src/hle/opga/milestones.cpp): with OPGA_TRACE_NATIVE=1 every native call is counted by
// its guest call site (LR) and the hottest sites are printed once per second; when no frame is copied for three
// seconds, the next native call also prints the calling guest thread's stack backchain (r1), and writes MEM1 to
// the file OPGA_STALL_MEM1 names, if set.
extern "C" bool g_opgaTraceNative;
extern "C" void OpgaNativeHit(uint32_t lr, uint32_t sp);

template <auto Target>
struct AbiRawCpuThunk {
    static void Invoke(CpuContext* cpu) {
        if (g_opgaTraceNative) OpgaNativeHit(cpu->lr, cpu->gpr[1]);
        if constexpr (std::is_invocable_v<decltype(Target), CpuContext*>) {
            (void)Target(cpu);
        } else {
            AbiCall<std::remove_pointer_t<decltype(Target)>>::InvokeCpu(Target, cpu);
        }
    }
};

// The provider macros of platform sites, OPGA_PLATFORM / OPGA_PLATFORM_BASE (the site layer, mods/sites.h). Host code
// is registered at a guest address only through a sites.toml row: those providers, or the Hook Hub on a wrap site.
#include "mods/site_adapter.h"
