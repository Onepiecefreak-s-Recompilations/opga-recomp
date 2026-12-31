#pragma once

// OPGA is a single-region (GameCube NTSC-U, GOQEAF) build: a guest address is the address in main.dol.
//
//   MKW_GADDR(GGGGGGGG /*mkw:MMMMMMMM*/)       guest function or data address used by HLE code (G = GOQEAF, M = MKWii)
//   MKW_GADDR_CT(GGGGGGGG /*mkw:MMMMMMMM*/)    same; spelled separately where a constant expression is needed
//
// The /*mkw:...*/ comment records the upstream address tools/rebind-runtime.mjs mapped it from.

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace GuestRegion {

struct Facts {
    const char* gameId;
    uint32_t gameCode;
    uint32_t viTvFormat;
    uint32_t mem1ArenaLo;
};

// OPGA NTSC-U (GameCube): game code 'GOQE' (boot.bin GOQEAF), VI tv format 0 (NTSC).
// MEM1 arena lo 0x8040E4A0: ALIGN32 of the initial stack top 0x8040E490 (__init_registers r1 = bss end 0x803FE490 +
// 0x10000, vault entities/main-dol-layout), the ArenaLo Dolphin reports for GOQEAF. OSInit 801F56D8 takes ArenaLo
// from BootInfo +0x30 when it is non-zero (801F57DC-801F57FC; vault entities/battle-pause-menu-and-cheats, "OS
// arena"), and the runtime seeds 0x80000030 with this value (system_bridge.cpp). The bundled mods' blocks that once
// sat under it are in mod RAM (mods/mod_ram.h, docs/mod-system-phase3.md step 1).
// Source: vault entities/disc-layout (game id, region) and entities/main-dol-layout (DOL, __init_registers).
inline constexpr Facts kFacts = {"GOQEAF", 0x474F5145u, 0u, 0x8040E4A0u};

inline const Facts& CurrentFacts() noexcept { return kFacts; }

} // namespace GuestRegion

#define MKW_GADDR(pal) (0x##pal##u)
#define MKW_GADDR_CT(pal) (0x##pal##u)

// OPGA port markers written by tools/rebind-runtime.mjs.
// OPGA_UNBOUND: an upstream MKWii HLE registration with no OPGA counterpart yet. Compiles to nothing, so the
// translated SDK code at the OPGA address runs instead. The translator's registration regex does not match it.
#ifndef OPGA_UNBOUND
#define OPGA_UNBOUND(...)
#endif
// OPGA_TODO: an upstream MKWii guest address with no OPGA counterpart yet. Many sites are namespace-scope
// constants that are evaluated during static initialization, so the marker cannot be fatal on evaluation. It
// yields a poison guest address 0xF0xxxxxx (low 24 bits of the MKWii address) in an unmapped region: the first
// load/store/call through it faults, and a crash naming 0xF0xxxxxx means "unported MKWii 0x80xxxxxx".
namespace OpgaTodo {
[[noreturn]] inline void Fatal(const char* what, uint32_t mkwAddress) noexcept {
    std::fprintf(stderr, "[opga] FATAL: runtime reached an unported MKW %s 0x%08X (see projects/opga/rebind_report.md)\n",
                 what, mkwAddress);
    std::fflush(stderr);
    std::abort();
}
inline constexpr uint32_t kPoisonBase = 0xF0000000u;
template <uint32_t Mkw> constexpr uint32_t Address() noexcept { return kPoisonBase | (Mkw & 0x00FFFFFFu); }
inline bool IsPoison(uint32_t address) noexcept { return (address & 0xFF000000u) == kPoisonBase; }
}
#define OPGA_TODO(kind, mkw) OPGA_TODO_##kind(mkw)
#define OPGA_TODO_MKW_GADDR(mkw) (::OpgaTodo::Address<0x##mkw##u>())
#define OPGA_TODO_MKW_GADDR_CT(mkw) (::OpgaTodo::Address<0x##mkw##u>())

