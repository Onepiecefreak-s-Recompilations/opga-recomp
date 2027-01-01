// The save sanitiser and load repair (runtime/include/mods/sanitiser.h; docs/mod-system-phase4.md G15 and step 6).
#include "mods/sanitiser.h"

#include "memory.h"

#include <algorithm>
#include <cstdio>
#include <string_view>

namespace mods::sanitiser {
namespace {

Sink& SinkRef() {
    static Sink sink;
    return sink;
}

std::string Hex(uint32_t value, uint32_t width) {
    char text[16];
    std::snprintf(text, sizeof(text), width == 1 ? "0x%02X" : "0x%X", value);
    return text;
}

std::string Where(const Event& event) {
    return event.field + " row " + std::to_string(event.row) + " [" + std::to_string(event.index) + "]";
}

void Emit(const Event& event, uint32_t width) {
    std::string line = "[mods] sanitiser: ";
    switch (event.kind) {
    case Event::Kind::Sanitised:
        line += Where(event) + " " + event.stringId + " (" + Hex(event.value, width) + ") -> " + Hex(event.replacement, width) +
                " in the card copy (" + event.mod + ")";
        break;
    case Event::Kind::Restored:
        line += "restored " + Where(event) + " = " + event.stringId + " (" + Hex(event.replacement, width) + ", " +
                event.mod + ")";
        break;
    case Event::Kind::NotRestored:
        line += "not restored " + Where(event) + " = " + event.stringId + " (" + event.mod + "): " + event.note;
        break;
    case Event::Kind::Repaired:
        line += "load repair: " + Where(event) + " holds " + Hex(event.value, width) + ", not a vanilla value; set to " +
                Hex(event.replacement, width);
        break;
    case Event::Kind::RepairedOnSave:
        line += Where(event) + " holds " + Hex(event.value, width) + ", not a vanilla value; " +
                Hex(event.replacement, width) + " in the card copy";
        break;
    }
    std::fprintf(stderr, "%s\n", line.c_str());
    std::fflush(stderr);
    if (SinkRef()) SinkRef()(event);
}

const extended_record::EntryInfo* AddedEntry(FieldKey key, uint32_t id) {
    if (key == FieldKey::Area) return nullptr;
    const extended_record::Key want = key == FieldKey::Character ? extended_record::Key::Character : extended_record::Key::Support;
    for (const extended_record::EntryInfo& entry : extended_record::Current().entries) {
        if (entry.key == want && entry.id == id) return &entry;
    }
    return nullptr;
}

const extended_record::EntryInfo* AddedEntry(FieldKey key, const std::string& stringId) {
    if (key == FieldKey::Area) return nullptr;
    const extended_record::Key want = key == FieldKey::Character ? extended_record::Key::Character : extended_record::Key::Support;
    for (const extended_record::EntryInfo& entry : extended_record::Current().entries) {
        if (entry.key == want && entry.stringId == stringId) return &entry;
    }
    return nullptr;
}

// An added entry's save_fallback is a vanilla id of its own registry (registry.cpp); anything else is not used.
uint32_t FallbackOf(const Field& field, const extended_record::EntryInfo& entry) {
    const uint32_t vanilla = field.key == FieldKey::Character ? kVanillaCharacters : kVanillaSupports;
    if (entry.saveFallback >= 0 && static_cast<uint64_t>(entry.saveFallback) < vanilla) {
        return static_cast<uint32_t>(entry.saveFallback);
    }
    return RepairValue(field);
}

// The record's compare copy (+0x2218, vault entities/save-record "Records in memory"): LoadSave and LoadSaveKeepSound
// refresh it from the loaded record inside their body, before record.loaded runs, and HasUnsavedChanges 800760D8
// compares the two. A repair or restore changes the compare copy's field the same way where it holds the same value,
// so a load alone is never an unsaved change.
void Mirror(uint32_t record, const Field& field, uint32_t row, uint32_t index, uint32_t before, uint32_t after) {
    const uint32_t compare = record + extended_record::kRecordSize;
    if (!Memory::Contains(compare, extended_record::kRecordSize)) return;
    if (ReadField(compare, field, row, index) == before) WriteField(compare, field, row, index, after);
}

}  // namespace

const char* FieldKeyName(FieldKey key) {
    switch (key) {
    case FieldKey::Character: return "character";
    case FieldKey::Support: return "support";
    case FieldKey::Area: return "area";
    }
    return "?";
}

const char* EventKindName(Event::Kind kind) {
    switch (kind) {
    case Event::Kind::Sanitised: return "sanitised";
    case Event::Kind::Restored: return "restored";
    case Event::Kind::NotRestored: return "not restored";
    case Event::Kind::Repaired: return "repaired";
    case Event::Kind::RepairedOnSave: return "repaired on save";
    }
    return "?";
}

bool VanillaValue(const Field& field, uint32_t value) {
    if (field.key == FieldKey::Area) return true;
    if (field.empty >= 0 && value == static_cast<uint32_t>(field.empty)) return true;
    const uint32_t vanilla = field.key == FieldKey::Character ? kVanillaCharacters : kVanillaSupports;
    if (value < vanilla) return true;
    // The high-score character: player 1 of a one-player special game (0x19) and "no BattleParam" (-1).
    if (std::string_view(field.name) == "ranking.character" && (value == 0x19u || value == 0xFFFFFFFFu)) return true;
    return false;
}

uint32_t RepairValue(const Field& field) { return field.empty >= 0 ? static_cast<uint32_t>(field.empty) : kLuffy; }

uint32_t FieldAddress(uint32_t record, const Field& field, uint32_t row, uint32_t index) {
    return record + field.offset + field.stride * row + field.width * index;
}

uint32_t ReadField(uint32_t record, const Field& field, uint32_t row, uint32_t index) {
    const uint32_t address = FieldAddress(record, field, row, index);
    return field.width == 1 ? Memory::Read8(address) : Memory::Read32(address);
}

void WriteField(uint32_t record, const Field& field, uint32_t row, uint32_t index, uint32_t value) {
    const uint32_t address = FieldAddress(record, field, row, index);
    if (field.width == 1) Memory::Write8(address, static_cast<uint8_t>(value));
    else Memory::Write32(address, value);
}

const Field* FindField(const std::string& name) {
    for (const Field& field : kFields) {
        if (name == field.name) return &field;
    }
    return nullptr;
}

void SetSink(Sink sink) { SinkRef() = std::move(sink); }

std::map<std::string, std::vector<save_store::SanitisedField>> Sanitise(uint32_t buffer, bool quiet) {
    std::map<std::string, std::vector<save_store::SanitisedField>> out;
    if (!Memory::Contains(buffer, extended_record::kRecordSize)) return out;
    size_t count = 0;
    for (const Field& field : kFields) {
        if (field.key == FieldKey::Area) continue;
        for (uint32_t row = 0; row < field.rows; ++row) {
            for (uint32_t index = 0; index < field.count; ++index) {
                const uint32_t value = ReadField(buffer, field, row, index);
                if (VanillaValue(field, value)) continue;
                Event event;
                event.field = field.name;
                event.row = row;
                event.index = index;
                event.value = value;
                if (const extended_record::EntryInfo* entry = AddedEntry(field.key, value)) {
                    event.kind = Event::Kind::Sanitised;
                    event.replacement = FallbackOf(field, *entry);
                    event.stringId = entry->stringId;
                    event.mod = entry->mod;
                    out[entry->mod].push_back({field.name, row, index, entry->stringId, event.replacement});
                } else {
                    event.kind = Event::Kind::RepairedOnSave;
                    event.replacement = RepairValue(field);
                }
                WriteField(buffer, field, row, index, event.replacement);
                ++count;
                if (!quiet) Emit(event, field.width);
            }
        }
    }
    if (count != 0 && !quiet) {
        std::fprintf(stderr, "[mods] sanitiser: %zu field%s given a vanilla value in the card copy\n", count,
                     count == 1 ? "" : "s");
        std::fflush(stderr);
    }
    return out;
}

size_t Repair(uint32_t record) {
    if (!Memory::Contains(record, extended_record::kRecordSize)) return 0;
    size_t count = 0;
    for (const Field& field : kFields) {
        if (field.key == FieldKey::Area) continue;
        for (uint32_t row = 0; row < field.rows; ++row) {
            for (uint32_t index = 0; index < field.count; ++index) {
                const uint32_t value = ReadField(record, field, row, index);
                if (VanillaValue(field, value)) continue;
                Event event;
                event.kind = Event::Kind::Repaired;
                event.field = field.name;
                event.row = row;
                event.index = index;
                event.value = value;
                event.replacement = RepairValue(field);
                WriteField(record, field, row, index, event.replacement);
                Mirror(record, field, row, index, value, event.replacement);
                ++count;
                Emit(event, field.width);
            }
        }
    }
    return count;
}

RestoreResult Restore(uint32_t record, const save_store::Image* image, const std::vector<std::string>& modsOn,
                      std::optional<uint32_t> loadedSum) {
    RestoreResult result;
    if (image == nullptr || !Memory::Contains(record, extended_record::kRecordSize)) return result;
    for (const std::string& mod : modsOn) {
        const auto found = image->mods.find(mod);
        if (found == image->mods.end()) continue;
        const save_store::ModData& data = found->second;
        if (!data.sanitised.empty() && loadedSum && data.cardSum && *data.cardSum != *loadedSum) result.stampMismatch = true;
        for (const save_store::SanitisedField& item : data.sanitised) {
            ++result.items;
            Event event;
            event.field = item.field;
            event.row = item.row;
            event.index = item.index;
            event.stringId = item.value;
            event.mod = mod;
            const Field* field = FindField(item.field);
            uint32_t width = 4;
            if (field == nullptr || field->key == FieldKey::Area || item.row >= field->rows || item.index >= field->count) {
                event.kind = Event::Kind::NotRestored;
                event.note = "no such record field";
            } else {
                width = field->width;
                const extended_record::EntryInfo* entry = AddedEntry(field->key, item.value);
                const uint32_t now = ReadField(record, *field, item.row, item.index);
                event.value = now;
                if (entry == nullptr || entry->mod != mod) {
                    event.kind = Event::Kind::NotRestored;
                    event.note = "the entry is not registered in this start";
                } else if (now != item.fallback) {
                    event.kind = Event::Kind::NotRestored;
                    event.note = "the field holds " + Hex(now, width) + ", not the fallback " + Hex(item.fallback, width) +
                                 " (the card changed since)";
                } else {
                    event.kind = Event::Kind::Restored;
                    event.replacement = entry->id;
                    WriteField(record, *field, item.row, item.index, entry->id);
                    Mirror(record, *field, item.row, item.index, now, entry->id);
                }
            }
            if (event.kind == Event::Kind::Restored) ++result.restored;
            else ++result.notRestored;
            Emit(event, width);
        }
    }
    if (result.items != 0) {
        std::fprintf(stderr, "[mods] sanitiser: %zu of %zu sanitised field%s restored in record 0x%08X%s\n", result.restored,
                     result.items, result.items == 1 ? "" : "s", record,
                     result.stampMismatch ? " (the card was written elsewhere: restored where the fallback is still there)"
                                          : "");
        std::fflush(stderr);
    }
    return result;
}

void ResetForTests() { SinkRef() = nullptr; }

}  // namespace mods::sanitiser
