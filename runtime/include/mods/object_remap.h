#pragma once

// Based items through the `remap` quirk (mod system phase 9 step 8, docs/mod-system-phase9.md L8, step 8).
//
// The translator rewrites every [[quirk]] row of projects/opga/tables.toml with test = "remap" and key "object_type" (the
// type-test census of step 8: the compares of an object type with an item / hazard id 0x1000-0x12FF and the subi before
// each switch on one) to read base_of(type) instead of the type: a big-endian halfword of the object_type remap table in
// the tables region (tables::RemapTable, 0x10000 entries), where entry id = the id's base and 0 = the id itself (so a
// region nobody wrote is the identity). Before the first guest instruction (mods::FillTableCopies) the runtime writes
// the identity and then each added item's and hazard's base (item_types::Plan; a base that is itself an added type is
// followed to its vanilla base), so a based item takes its base's case in every switch and its base's side of every
// "what touched me" test, while its own id stays in the object (+0x18), its record and its hit rows.
//
// No mod adds an item: the table is the identity and every rewritten instruction reads the vanilla type.

#include "mods/item_types.h"
#include "mods/tables.h"
#include "mods/tables_layout.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace mods::object_remap {

inline constexpr const char* kKey = "object_type";

// The based ids of `plan` and their vanilla bases, in id order (pure). A chain through added types ends at the first
// vanilla id; a cycle or a base outside the table is a problem and the id is left out.
std::vector<std::pair<uint32_t, uint32_t>> Entries(const item_types::Plan& plan, uint32_t entries, std::vector<std::string>& problems);

struct WriteResult {
    uint32_t table = 0;          // the table's address; 0: no remap table linked (nothing written)
    uint32_t entries = 0;
    std::vector<std::pair<uint32_t, uint32_t>> based;   // the entries written besides the identity
    std::vector<std::string> problems;
};
// Writes the identity and the based entries of `plan` into `table` through `memory`.
WriteResult Write(const tables::RemapTable& table, const item_types::Plan& plan, tables::GuestMemory& memory);
// The table of the linked words (tables::FindRemapTable(kKey)), written; table = 0 when the product has none.
WriteResult WriteLinked(const item_types::Plan& plan, tables::GuestMemory& memory);

// The log line ("[mods] object remap: 3 based type(s) in the object_type table 0x... (0x10000 halfwords): 0x1300 -> 0x1007, ...").
std::string Describe(const WriteResult& result);

}  // namespace mods::object_remap
