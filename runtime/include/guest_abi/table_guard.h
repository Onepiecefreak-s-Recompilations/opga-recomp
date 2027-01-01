#pragma once

// The table guard of the mod system (phase 4 step 2, docs/mod-system-phase4.md G17). Only a translation with
// --table-guard (tools/build.ps1 -TableGuard, build/guard) includes this header: before every load and store whose
// address does not fold, the translated code runs MKW_TABLE_GUARD(ea, pc). An address inside the span of the relocated
// tables' vanilla rows goes to mods::tables::GuardHit (runtime/src/mods/tables_relocation.cpp), which logs a read or
// write of an original table the relocation map missed. Release translations never emit the macro.

#include <cstdint>

extern "C" uint32_t g_mkwTableGuardLo;    // the lowest vanilla byte of a relocated table
extern "C" uint32_t g_mkwTableGuardSpan;  // up to the highest end; 0 until a guard layout is registered
extern "C" void MkwTableGuardHit(uint32_t ea, uint32_t pc);

#define MKW_TABLE_GUARD(ea, pc)                                                        \
    do {                                                                               \
        const uint32_t mkw_table_guard_ea_ = static_cast<uint32_t>(ea);                \
        if (mkw_table_guard_ea_ - g_mkwTableGuardLo < g_mkwTableGuardSpan)             \
            MkwTableGuardHit(mkw_table_guard_ea_, (pc));                               \
    } while (false)
