#pragma once

// The report rows of the script host (mods/script_host.h; docs/mod-system-phase3.md step 4): one per user mod with a
// [scripts] entry, in load order. Plain data so the report (mods/report.h) does not depend on the host.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace mods {

// The calls of one handler of a VM ("load" for the entry chunk, a hook point's name for a handler).
struct ScriptHandlerRow {
    std::string name;
    uint64_t calls = 0;
    double maxMs = 0.0;      // the longest call
    uint64_t slowCalls = 0;  // calls over the warning limit (2 ms; not counted for "load")
};

struct ScriptRow {
    std::string mod;
    std::string entry;                       // "scripts/main.luau"
    std::vector<std::string> modules;        // the modules loaded, the entry first
    size_t snapshotFiles = 0;                // the *.luau / *.lua files of scripts/ read when the VM was made
    size_t memoryBytes = 0;                  // the VM's allocation total now
    size_t peakBytes = 0;
    std::vector<std::string> subscriptions;  // what the API subscribed for the VM (phase 3 step 5)
    bool stopped = false;
    std::string error;                       // the first error ("scripts/main.luau:3: ..."), "" while running
    std::vector<std::string> traceback;      // its traceback, one line each
    std::vector<ScriptHandlerRow> handlers;  // by first call
};

}  // namespace mods
