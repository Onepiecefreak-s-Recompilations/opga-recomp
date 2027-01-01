#pragma once

// The save sanitiser and load repair (docs/mod-system-design.md 13 "The card stays a vanilla save";
// docs/mod-system-phase4.md G15 and step 6): the id-valued fields of the save record (projects/opga/tables.toml
// [[record_field]], vault entities/save-record "Id fields") never reach the memory card with an extended id or any other
// value vanilla code does not write, so the GCI stays a save that Dolphin, real hardware and a vanilla runtime read.
//
//   - Sanitise (record.sanitise, a post hook on CreateSaveBuffer 80076554): in the card copy only (the heap block the
//     card task copies behind its header and checksums later; vault entities/save-record "The card copy"), a field
//     holding an added entry's id gets the entry's save_fallback (a vanilla id), else the field's empty value (0x19 crew,
//     0x37 supports), else vanilla:luf (0) for a field without one. Each such field is an Item the mod save store keeps
//     in the entry's mod file ([[sanitised]], mods/save_store.h). Any other value outside the vanilla range is repaired
//     in the copy the same way (no Item). The live record is not touched.
//   - Repair (record.loaded, after LoadSave 8007621C / LoadSaveKeepSound 800763B8 accepted a buffer): a field of the
//     loaded record holding a value outside the vanilla range (a hand-edited or foreign card: extended ids never reach
//     a card this runtime writes) becomes the field's empty value, or vanilla:luf for a field without one, and is logged.
//   - Restore (record.loaded, after the repair and the extended record's image): an Item of a mod that is on, whose
//     entry is still registered, is written back (the entry's id of this installation) where the field still holds the
//     fallback the store expects; a field that holds something else was changed since (by a vanilla runtime or another
//     installation) and keeps its value. A card whose stamp (the GANB checksum word) is not the one the mod file was
//     written with is restored by the same per-field rule, with a report note.
//
// Vanilla values (Ghidra project opga, filed in vault entities/save-record "Id fields" with step 6): characters 0-0x17,
// supports 0-0x35, plus the field's empty value; the high-score character also holds 0x19 (player 1 of a one-player
// special game, KSBattleMenu::ApplyExitSettings 801ADA80) and -1 (GetPlayerCharacter 8005A460 with no BattleParam).
// adventure.position (area, node, event) has no registry and no proven bound: it is neither sanitised nor repaired.

#include "mods/extended_record.h"
#include "mods/save_store.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace mods::sanitiser {

enum class FieldKey : uint8_t { Character = 0, Support = 1, Area = 2 };
const char* FieldKeyName(FieldKey key);  // "character", "support", "area"

// One [[record_field]] row of projects/opga/tables.toml (the test opga_sanitiser_tests compares the two).
struct Field {
    const char* name;
    FieldKey key;
    uint32_t offset;  // record offset of row 0, field 0
    uint32_t stride;  // bytes per row
    uint32_t rows;
    uint32_t count;   // fields per row
    uint32_t width;   // bytes per field: 1 or 4
    int64_t empty;    // the empty value; -1: none
};
inline constexpr Field kFields[] = {
    {"ranking.character", FieldKey::Character, 0x740u, 0x2Cu, 31u, 5u, 4u, -1},
    {"password_fighter.character", FieldKey::Character, 0xC94u, 0x1Cu, 4u, 1u, 4u, -1},
    {"adventure.crew", FieldKey::Character, 0x165Fu, 0x214u, 5u, 8u, 1u, 0x19},
    {"adventure.supports", FieldKey::Support, 0x1667u, 0x214u, 5u, 15u, 1u, 0x37},
    {"adventure.position", FieldKey::Area, 0x165Cu, 0x214u, 5u, 3u, 1u, -1},
};
inline constexpr size_t kFieldCount = sizeof(kFields) / sizeof(kFields[0]);
inline constexpr uint32_t kVanillaCharacters = 0x18u;  // the character registry's 24 vanilla entries
inline constexpr uint32_t kVanillaSupports = 0x36u;    // the support registry's 54
inline constexpr uint32_t kLuffy = 0u;                 // vanilla:luf, the fallback of a field without an empty value

// The field's value is one vanilla code writes (a vanilla id, the empty value, a known sentinel). Always true for a
// field without a registry (adventure.position).
bool VanillaValue(const Field& field, uint32_t value);
// The value a field gets instead of a value it may not hold: the empty value, else vanilla:luf.
uint32_t RepairValue(const Field& field);
uint32_t FieldAddress(uint32_t record, const Field& field, uint32_t row, uint32_t index);
uint32_t ReadField(uint32_t record, const Field& field, uint32_t row, uint32_t index);
void WriteField(uint32_t record, const Field& field, uint32_t row, uint32_t index, uint32_t value);
const Field* FindField(const std::string& name);

// What the sanitiser did to one field (the rows of the report's "Saves").
struct Event {
    enum class Kind { Sanitised, Restored, NotRestored, Repaired, RepairedOnSave };
    Kind kind = Kind::Sanitised;
    std::string field;
    uint32_t row = 0, index = 0;
    uint32_t value = 0;        // the value found (Repaired: the foreign value; Sanitised / Restored: the entry's id)
    uint32_t replacement = 0;  // the value written (Sanitised / Repaired: the fallback; Restored: the id)
    std::string stringId;      // the entry, for Sanitised / Restored / NotRestored
    std::string mod;           // the entry's mod
    std::string note;          // NotRestored: why
};
const char* EventKindName(Event::Kind kind);  // "sanitised", "restored", "not restored", "repaired", "repaired on save"
using Sink = std::function<void(const Event&)>;
// Each event goes to stderr as a "[mods] sanitiser: ..." line and to the sink (mods::Boot: the report's "Saves").
void SetSink(Sink sink);

// The added entries come from extended_record::Current().entries (the live registries of this start).
// Sanitises the card copy at `buffer` (record layout, at least 0x2218 bytes); returns the items the store keeps, by mod.
// `quiet`: no log line and no event (the test dump of OPGA_TEST_RECORD_DUMP).
std::map<std::string, std::vector<save_store::SanitisedField>> Sanitise(uint32_t buffer, bool quiet = false);
// Repair and Restore change the record's compare copy (+0x2218) the same way where it holds the same value (the load
// functions refresh it before record.loaded), so a load alone is no unsaved change (HasUnsavedChanges 800760D8).
// Repairs the loaded record; returns the fields repaired.
size_t Repair(uint32_t record);

struct RestoreResult {
    size_t items = 0;      // items of the mods that are on
    size_t restored = 0;
    size_t notRestored = 0;
    bool stampMismatch = false;  // a mod file's card sum is not the loaded card's
};
// Restores the items of `image` (may be null) of the mods in `modsOn` into `record`. `loadedSum`: the GANB checksum
// word of the card copy just loaded, when known.
RestoreResult Restore(uint32_t record, const save_store::Image* image, const std::vector<std::string>& modsOn,
                      std::optional<uint32_t> loadedSum);

// Tests: forget the sink.
void ResetForTests();

}  // namespace mods::sanitiser
