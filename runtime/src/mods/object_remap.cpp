// Based items through the remap quirk (runtime/include/mods/object_remap.h; docs/mod-system-phase9.md L8, step 8).
#include "mods/object_remap.h"

#include <cstdio>
#include <set>

namespace mods::object_remap {

std::vector<std::pair<uint32_t, uint32_t>> Entries(const item_types::Plan& plan, uint32_t entries, std::vector<std::string>& problems) {
    std::vector<std::pair<uint32_t, uint32_t>> out;
    for (const item_types::Type& type : plan.types) {
        uint32_t base = type.base;
        std::set<uint32_t> seen{type.id};
        bool ok = true;
        // A base that is itself an added type: follow it to its vanilla base.
        while (const item_types::Type* next = plan.Find(base)) {
            if (!seen.insert(base).second) {
                problems.push_back(type.stringId + ": its base chain loops; the type keeps its own id in the remap table");
                ok = false;
                break;
            }
            base = next->base;
        }
        if (!ok) continue;
        if (type.id >= entries || base >= entries || base == 0) {
            char text[160];
            std::snprintf(text, sizeof(text), "%s: id 0x%X or base 0x%X lies outside the 0x%X-entry remap table", type.stringId.c_str(),
                          type.id, base, entries);
            problems.push_back(text);
            continue;
        }
        out.emplace_back(type.id, base);
    }
    return out;
}

WriteResult Write(const tables::RemapTable& table, const item_types::Plan& plan, tables::GuestMemory& memory) {
    WriteResult result;
    result.table = table.address;
    result.entries = table.entries;
    std::vector<uint8_t> bytes(size_t{table.entries} * 2);
    for (uint32_t id = 0; id < table.entries; ++id) {
        bytes[2 * id] = static_cast<uint8_t>(id >> 8);
        bytes[2 * id + 1] = static_cast<uint8_t>(id);
    }
    result.based = Entries(plan, table.entries, result.problems);
    for (const auto& [id, base] : result.based) {
        bytes[2 * id] = static_cast<uint8_t>(base >> 8);
        bytes[2 * id + 1] = static_cast<uint8_t>(base);
    }
    if (!memory.Write(table.address, bytes.data(), bytes.size())) {
        char text[128];
        std::snprintf(text, sizeof(text), "the %s remap table at 0x%08X (0x%X halfwords) cannot be written", table.key, table.address,
                      table.entries);
        result.problems.push_back(text);
        result.based.clear();
    }
    return result;
}

WriteResult WriteLinked(const item_types::Plan& plan, tables::GuestMemory& memory) {
    const tables::RemapTable* table = tables::FindRemapTable(kKey);
    if (table == nullptr) {
        WriteResult none;
        if (!plan.types.empty()) {
            none.problems.push_back("this build has no object_type remap table (tables.toml without remap rows, or not relocated): "
                                    "added items and hazards do not take their base's type cases");
        }
        return none;
    }
    return Write(*table, plan, memory);
}

std::string Describe(const WriteResult& result) {
    char head[160];
    std::snprintf(head, sizeof(head), "[mods] object remap: %zu based type(s) in the object_type table 0x%08X (0x%X halfwords)",
                  result.based.size(), result.table, result.entries);
    std::string text = head;
    for (size_t i = 0; i < result.based.size(); ++i) {
        char item[40];
        std::snprintf(item, sizeof(item), "%s0x%X -> 0x%X", i == 0 ? ": " : ", ", result.based[i].first, result.based[i].second);
        text += item;
    }
    return text;
}

}  // namespace mods::object_remap
