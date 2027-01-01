#include "abi_bridge.h"
#include "mods/boot.h"
#include "mods/mod_ram.h"
#include "system_bridge.h"
#include "memory_slow_test_support.h"
#include "runtime_product.h"

#include <iostream>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace {
CpuContext g_cpu{};
std::unordered_map<uint32_t, uint32_t> g_words;
std::vector<uint32_t> g_calls;
unsigned g_unwound = 0;
unsigned g_caught = 0;
bool g_invalidContext = false;
bool g_dataLoaded = false;
int g_tablePatches = 0;            // mods::ApplyTablePatches calls
bool g_tablesAfterData = false;    // ... after InitializeDataSections
int g_tableFills = 0;              // mods::FillTableCopies calls (phase 4 step 2)
bool g_fillBeforePatches = false;  // ... after InitializeDataSections, before ApplyTablePatches
int g_modRamInits = 0;             // mods::modram::InitializeGuest calls
bool g_modRamAfterInit = false;    // ... after Memory::Init, before the DOL load
bool g_memoryInit = false;
constexpr uint32_t kCtorBase = 0x80100000;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
struct UnwindCounter {
    ~UnwindCounter() { ++g_unwound; }
};
}

Memory::Config Memory::Config::GameCubeDefaults() { return {}; }
void Memory::Init(const Config&) {
    g_words.clear();
    g_memoryInit = true;
}
// Mod RAM (mods/mod_ram.h, docs/mod-system-phase3.md step 1): the thunk pool is filled once guest memory exists.
bool mods::modram::InitializeGuest() {
    ++g_modRamInits;
    g_modRamAfterInit = g_memoryInit && !g_dataLoaded;
    return true;
}
Memory::AccessViolation::AccessViolation(uint32_t address, size_t length, std::string_view reason)
    : std::runtime_error(std::string(reason)), address_(address), length_(length), reason_(reason) {}
bool Memory::Contains(uint32_t, size_t) { return false; }
uint8_t* Memory::GetPointer(uint32_t address, size_t length) {
    throw AccessViolation(address, length, "unmapped test memory");
}
uint32_t MemoryInline::Read32Slow(uint32_t address) {
    const auto found = g_words.find(address);
    if (found == g_words.end()) throw Memory::AccessViolation(address, 4, "unmapped test word");
    return found->second;
}
void MemoryInline::Write32Slow(uint32_t address, uint32_t value) { g_words[address] = value; }

namespace RuntimeProduct {
const Descriptor& Active() noexcept {
    static const Descriptor descriptor{"test"};
    return descriptor;
}
}
extern "C" {
extern const uint32_t kGuestMapSymbolCount = 0;
extern const uint32_t kGuestMapSymbolAddresses[] = {0};
extern const char* const kGuestMapSymbolNames[] = {""};
void InitializeDataSections() {
    g_dataLoaded = true;
    // OPUA .ctors (0x804FFC00, 0x180 bytes): if the runtime ever walked them again, these entries would be called.
    for (uint32_t i = 0; i < 6; ++i) g_words[0x804FFC00u + 4 * i] = kCtorBase + 4 * i;
}
}
// The mods' table patches (mods/boot.h, docs/mod-system-phase2.md step 5) go in after the DOL and before guest code.
// The copies of the relocated tables (phase 4 step 2, G6) are filled after the DOL load and before the patches.
void mods::FillTableCopies() {
    ++g_tableFills;
    g_fillBeforePatches = g_dataLoaded && g_tablePatches == 0 && g_calls.empty();
}
void mods::ApplyTablePatches() {
    ++g_tablePatches;
    g_tablesAfterData = g_dataLoaded && g_calls.empty();
}
void InitializePersistentCpuContext() { g_cpu = {}; }
CpuContext& GetPersistentCpuContext() { return g_cpu; }
std::optional<TranslatedFunctionInfo> FindNearestTranslatedFunction(uint32_t) { return std::nullopt; }
const TranslatedFunctionInfo* TranslatedFunctionRegistry::FindByAddressPtr(uint32_t address) {
    static const TranslatedFunctionInfo info{kCtorBase, "test ctor"};
    return address >= kCtorBase && address < kCtorBase + 24 ? &info : nullptr;
}
void InvokeIndirectCpu(uint32_t address, CpuContext* cpu) {
    g_invalidContext |= cpu != &g_cpu || g_currentCpuContext != cpu ||
        cpu->gpr[1] != 0x81700000 || !g_suppressSehReporting || g_sehJumpTarget == nullptr;
    g_calls.push_back(address);
    cpu->gpr[1] = 0;
    const uint32_t index = (address - kCtorBase) / 4;
    if (index == 4) {
#ifdef _WIN32
        longjmp(*g_sehJumpTarget, 1);
#else
        siglongjmp(*g_sehJumpTarget, 1);
#endif
    }
    UnwindCounter counter;
    switch (index) {
    case 0: throw std::runtime_error("escaped constructor");
    case 1: throw Memory::AccessViolation(0xdeadbeef, 4, "escaped memory fault");
    case 2: throw 42;
    case 3:
        try { throw std::runtime_error("handled inside constructor"); }
        catch (const std::runtime_error&) { ++g_caught; }
        break;
    default: break;
    }
}

int main() {
    std::ostringstream log;
    auto* saved = std::cerr.rdbuf(log.rdbuf());
    try {
        CpuContext caller{};
        g_currentCpuContext = &caller;
        SystemBridge::Initialize();
        // OPUA: __start -> __init_user -> __init_cpp constructs the DOL statics itself, so the runtime must
        // not run any constructor a second time.
        Require(g_calls.empty(), "the runtime ran DOL static constructors that the game runs itself");
        Require(!g_invalidContext, "constructor context or recovery target was not prepared");
        Require(g_tablePatches == 1 && g_tablesAfterData,
                "the table patches were not applied once, after the DOL load and before guest code");
        Require(g_tableFills == 1 && g_fillBeforePatches,
                "the table copies were not filled once, after the DOL load and before the table patches");
        Require(g_modRamInits == 1 && g_modRamAfterInit,
                "mod RAM was not initialized once, after Memory::Init and before the DOL load");
        Require(!g_suppressSehReporting && g_sehJumpTarget == nullptr, "constructor recovery state leaked");
        Require(g_currentCpuContext == &caller, "constructor scope did not restore the caller context");
        Require(log.str().find("Executed 0 main DOL static constructors.") != std::string::npos,
                "unexpected constructor count");
        g_currentCpuContext = nullptr;
    } catch (const std::exception& error) {
        std::cerr.rdbuf(saved);
        std::cerr << error.what() << '\n' << log.str();
        return 1;
    }
    std::cerr.rdbuf(saved);
}
