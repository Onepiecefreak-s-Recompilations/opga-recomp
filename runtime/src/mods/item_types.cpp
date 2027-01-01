// Appended item and hazard types (mods/item_types.h; docs/mod-system-phase9.md L7, step 6). Pure code on the live item
// plan and byte buffers; the provider on FindInfo is in item_types_guest.cpp.
//
// Game facts (main.dol / Ghidra opga, read-only, 2027-01-01; vault entities/battle-items):
// - Type record (0xD0): +0x08 id, +0x0C category, +0x14 flags (bit 0x400000: indices already absolute), +0x18 model
//   count, +0x1C model key (the pack entry's key 2), +0x3C motion key, +0x50-+0x5C init / exit / update / draw.
//   LoadStageTable 80126014 copies (count 80126040 = stage + 0x75) x 0xD0 bytes, the built-ins from the copy formed at
//   80126070; RebaseResourceIndices 8012629C adds 0x176 / 0x174 for a type >= 0x1000 (801262B8 cmplwi 0x1000).
// - Hit-type row (0x8C): +0x00 type id, +0x04 break flags, +0x08 contact class, +0x10 hit shape, +0x14 attack count,
//   +0x18 attack-data pointer (0x50-byte records: word 0 attack type, word 1 reaction, word 2 hit type, s16 +0x10
//   damage). LoadStageTable's setup loop (80126094-80126270, end 801260A0) writes +0x20 / +0x34 / +0x48 / +0x5C and
//   +0x78 of every row up to the end word.
// - FindInfo 801248EC(type, n): pass 1 decrements n on each match and returns the match with n == 0 (80124934,
//   8012494C); a type with fewer than n + 1 rows gets its first (pass 2, 80124A28 / 80124A58); no match prints
//   0x8030E868 and returns row 224 (80124FEC-80125008).
#include "mods/item_types.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace mods::item_types {

namespace {

using registry::Kind;

std::string Hex(uint32_t value, int digits = 0) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%0*X", digits, value);
    return text;
}

uint32_t Get32(const uint8_t* p) {
    return (uint32_t{p[0]} << 24) | (uint32_t{p[1]} << 16) | (uint32_t{p[2]} << 8) | uint32_t{p[3]};
}

void Put32(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v >> 24);
    p[1] = static_cast<uint8_t>(v >> 16);
    p[2] = static_cast<uint8_t>(v >> 8);
    p[3] = static_cast<uint8_t>(v);
}

void Put16(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v >> 8);
    p[1] = static_cast<uint8_t>(v);
}

std::string CategoryName(uint32_t category) { return items::CategoryText(category); }

}  // namespace

const Type* Plan::Find(uint32_t id) const {
    for (const Type& type : types) {
        if (type.id == id) return &type;
    }
    return nullptr;
}

registry::CountSpaces Plan::Spaces() const {
    uint32_t records = 0;
    for (const Type& type : types) records += !written || type.record != 0 ? 1 : 0;
    registry::CountSpaces spaces;
    if (records != 0) spaces.push_back({"item", records});
    if (rows != 0) spaces.push_back({"hit_type", rows});
    return spaces;
}

std::string ModelEntryName(uint32_t id) {
    char text[24];
    std::snprintf(text, sizeof(text), "x%04x.gmf", id);
    return text;
}

std::string MotionEntryName(uint32_t id) {
    char text[24];
    std::snprintf(text, sizeof(text), "x%04x_00.gaf", id);
    return text;
}

Plan BuildPlan(const items::Plan& items, std::vector<ReportLine>& report) {
    Plan plan;
    for (const std::vector<items::Entry>* list : {&items.items, &items.hazards}) {
        for (const items::Entry& e : *list) {
            if (e.vanilla) {
                if (!e.editedBy.empty() && (!e.model.empty() || !e.motion.empty() || !e.attacks.empty())) {
                    report.push_back({ReportLine::Level::Warning, e.editedBy.back(),
                                      e.stringId + ": model, motion and attacks of a vanilla entry are not applied (phase 9 "
                                                   "step 6 appends the types mods add; the vanilla record and rows stay)"});
                }
                continue;
            }
            if (e.base < 0) {
                report.push_back({ReportLine::Level::Error, e.mod, e.stringId + " has no base; no type record is appended"});
                continue;
            }
            Type t;
            t.kind = e.kind;
            t.id = e.id;
            t.stringId = e.stringId;
            t.mod = e.mod;
            t.category = e.category;
            t.base = static_cast<uint32_t>(e.base);
            t.baseStringId = e.baseStringId;
            t.model = e.model;
            t.motion = e.motion;
            t.attacks = e.attacks;
            t.attackHitTypes = e.attackHitTypes;
            if (e.model.rfind("vanilla:", 0) == 0) {
                const items::Entry* from = items.Find(Kind::Item, e.model);
                if (from == nullptr) from = items.Find(Kind::Hazard, e.model);
                if (from != nullptr) {
                    t.modelFrom = from->id;
                    t.modelFromStringId = from->stringId;
                }
            } else if (!e.modelHost.empty()) {
                t.modelHost = e.modelHost;
            }
            if (!e.motionHost.empty()) t.motionHost = e.motionHost;
            plan.types.push_back(std::move(t));
        }
    }
    std::sort(plan.types.begin(), plan.types.end(), [](const Type& a, const Type& b) { return a.id < b.id; });
    uint32_t model = kFirstModelKey, motion = kFirstMotionKey;
    for (Type& t : plan.types) {
        if (!t.modelHost.empty()) {
            if (model > kLastModelKey) {
                report.push_back({ReportLine::Level::Error, t.mod,
                                  t.stringId + ": model '" + t.model + "' refused: the 7 free item model keys 0x29-0x2F of "
                                               "the stage packs are taken (a larger item model bank is not built); it "
                                               "keeps the model of " + t.baseStringId});
                t.modelHost.clear();
            } else {
                t.modelKey = static_cast<int32_t>(model++);
            }
        }
        if (!t.motionHost.empty()) {
            if (t.modelHost.empty()) {
                report.push_back({ReportLine::Level::Warning, t.mod,
                                  t.stringId + ": motion '" + t.motion + "' without a model file of its own is not added (the "
                                               "model keeps its motion)"});
                t.motionHost.clear();
            } else if (motion > kLastMotionKey) {
                report.push_back({ReportLine::Level::Error, t.mod,
                                  t.stringId + ": motion '" + t.motion + "' refused: the free item motion keys 9-0x1F are "
                                               "taken; it keeps the base's motion"});
                t.motionHost.clear();
            } else {
                t.motionKey = static_cast<int32_t>(motion++);
            }
        }
    }
    return plan;
}

Plan& Live() {
    static Plan plan;
    return plan;
}

std::map<std::string, std::vector<ApfItemModel>> ArchiveModels(const Plan& plan) {
    std::map<std::string, std::vector<ApfItemModel>> out;
    for (const Type& t : plan.types) {
        if (t.modelKey >= 0 && !t.modelHost.empty()) {
            out[t.mod].push_back({ModelEntryName(t.id), 0x21, static_cast<uint32_t>(t.modelKey), t.id, t.modelHost, t.stringId});
        }
        if (t.motionKey >= 0 && !t.motionHost.empty()) {
            out[t.mod].push_back({MotionEntryName(t.id), 0x22, static_cast<uint32_t>(t.motionKey), t.id, t.motionHost, t.stringId});
        }
    }
    return out;
}

std::vector<uint8_t> MakeRecord(const uint8_t* baseRecord, const uint8_t* modelFromRecord, const Type& type) {
    std::vector<uint8_t> record(baseRecord, baseRecord + kRecordStride);
    Put32(&record[0x00], 0);   // list links (LoadStageTable's copy, CloneToList links objects to +4)
    Put32(&record[0x04], 0);
    Put32(&record[0x08], type.id);
    Put32(&record[0x0C], type.category);
    if (modelFromRecord != nullptr) {
        std::memcpy(&record[0x18], modelFromRecord + 0x18, 8);   // model count and key
        std::memcpy(&record[0x3C], modelFromRecord + 0x3C, 4);   // motion key
    }
    if (type.modelKey >= 0) {
        if (Get32(&record[0x18]) == 0) Put32(&record[0x18], 1);
        Put32(&record[0x1C], static_cast<uint32_t>(type.modelKey));
        if (type.motionKey < 0) Put32(&record[0x3C], 0xFFFFFFFFu);   // a new model has no motion of the base
    }
    if (type.motionKey >= 0) Put32(&record[0x3C], static_cast<uint32_t>(type.motionKey));
    Put32(&record[0x14], Get32(&record[0x14]) & ~kRebasedFlag);
    return record;
}

void ApplyAttacks(std::vector<uint8_t>& data, uint32_t count, const Type& type, std::vector<std::string>& problems) {
    for (size_t i = 0; i < type.attacks.size(); ++i) {
        const items::Attack& a = type.attacks[i];
        const uint32_t set = static_cast<uint32_t>(a.set.value_or(0));
        if (set >= count) {
            problems.push_back(type.stringId + ": attacks set " + std::to_string(set) + " is past the " +
                               std::to_string(count) + " attack record(s) of a row of " + type.baseStringId + " (ignored)");
            continue;
        }
        uint8_t* record = &data[set * kAttackStride];
        if (a.type) Put32(record + 0x00, static_cast<uint32_t>(*a.type));
        if (a.reaction) Put32(record + 0x04, static_cast<uint32_t>(*a.reaction));
        if (i < type.attackHitTypes.size() && type.attackHitTypes[i]) Put32(record + 0x08, *type.attackHitTypes[i]);
        if (a.damage) Put16(record + 0x10, static_cast<uint32_t>(*a.damage));
    }
}

std::vector<std::string> Write(Plan& plan, tables::GuestMemory& memory, uint32_t records, uint32_t recordCapacity,
                               uint32_t rows, uint32_t rowCapacity, const Allocate& allocate, std::vector<ReportLine>& lines) {
    std::vector<std::string> log;
    plan.written = true;
    plan.rows = 0;
    if (plan.types.empty()) return log;
    // The vanilla records and rows as the copies hold them.
    std::vector<uint8_t> recordBytes(kVanillaRecords * kRecordStride), rowBytes(kVanillaRows * kRowStride);
    if (!memory.Read(records, recordBytes.data(), recordBytes.size()) || !memory.Read(rows, rowBytes.data(), rowBytes.size())) {
        lines.push_back({ReportLine::Level::Error, "", "item types: cannot read the relocated item.type_records / item.hit_types"});
        return log;
    }
    const auto recordOf = [&](uint32_t id) -> const uint8_t* {
        for (uint32_t r = 0; r < kVanillaRecords; ++r) {
            if (Get32(&recordBytes[r * kRecordStride + 8]) == id) return &recordBytes[r * kRecordStride];
        }
        return nullptr;
    };
    uint32_t nextRecord = kVanillaRecords, nextRow = kVanillaRows;
    for (Type& t : plan.types) {
        const uint8_t* base = recordOf(t.base);
        if (base == nullptr) {
            t.problem = "no built-in record of its base " + Hex(t.base);
            lines.push_back({ReportLine::Level::Error, t.mod, t.stringId + ": " + t.problem + "; no type record is appended"});
            continue;
        }
        if (nextRecord >= recordCapacity) {
            t.problem = "item.type_records is full (" + std::to_string(recordCapacity) + " rows)";
            lines.push_back({ReportLine::Level::Error, t.mod, t.stringId + ": " + t.problem});
            continue;
        }
        std::vector<uint32_t> baseRows;
        for (uint32_t r = 0; r < kVanillaRows; ++r) {
            if (Get32(&rowBytes[r * kRowStride]) == t.base) baseRows.push_back(r);
        }
        if (nextRow + baseRows.size() > rowCapacity) {
            t.problem = "item.hit_types is full (" + std::to_string(rowCapacity) + " rows)";
            lines.push_back({ReportLine::Level::Error, t.mod, t.stringId + ": " + t.problem});
            continue;
        }
        const uint8_t* from = t.modelFrom ? recordOf(*t.modelFrom) : nullptr;
        const std::vector<uint8_t> record = MakeRecord(base, from, t);
        t.record = records + nextRecord * kRecordStride;
        if (!memory.Write(t.record, record.data(), record.size())) {
            t.problem = "cannot write its record";
            lines.push_back({ReportLine::Level::Error, t.mod, t.stringId + ": " + t.problem});
            t.record = 0;
            continue;
        }
        ++nextRecord;
        std::vector<std::string> problems;
        for (const uint32_t r : baseRows) {
            std::vector<uint8_t> row(&rowBytes[r * kRowStride], &rowBytes[r * kRowStride] + kRowStride);
            Put32(&row[0], t.id);
            const uint32_t count = Get32(&row[0x14]), pointer = Get32(&row[0x18]);
            if (!t.attacks.empty() && count != 0 && pointer != 0 && count < 0x100) {
                std::vector<uint8_t> data(count * kAttackStride);
                if (memory.Read(pointer, data.data(), data.size())) {
                    ApplyAttacks(data, count, t, problems);
                    const uint32_t copy = allocate ? allocate(static_cast<uint32_t>(data.size()), t.stringId + " attacks") : 0;
                    if (copy != 0 && memory.Write(copy, data.data(), data.size())) {
                        Put32(&row[0x18], copy);
                        ++t.attackCopies;
                    } else {
                        problems.push_back(t.stringId + ": no mod RAM for the attack records (the base's stay)");
                    }
                }
            }
            const uint32_t at = rows + nextRow * kRowStride;
            if (memory.Write(at, row.data(), row.size())) {
                t.rows.push_back(at);
                ++nextRow;
            }
        }
        std::sort(problems.begin(), problems.end());
        problems.erase(std::unique(problems.begin(), problems.end()), problems.end());
        for (const std::string& p : problems) lines.push_back({ReportLine::Level::Warning, t.mod, p});
        std::string rowText;
        for (const uint32_t at : t.rows) rowText += (rowText.empty() ? "" : ", ") + std::to_string((at - rows) / kRowStride);
        log.push_back("[mods] item type " + Hex(t.id, 4) + " " + t.stringId + ": record " + Hex(t.record) + " (row " +
                      std::to_string((t.record - records) / kRecordStride) + " of item.type_records), base " +
                      t.baseStringId + ", category " + std::to_string(t.category) + ", hit rows " +
                      (rowText.empty() ? std::string("none") : rowText) + (t.attackCopies ? ", attacks in mod RAM" : "") +
                      ", model key " + (t.modelKey >= 0 ? Hex(static_cast<uint32_t>(t.modelKey), 2) : std::string("the base's")) +
                      (t.motionKey >= 0 ? ", motion key " + Hex(static_cast<uint32_t>(t.motionKey), 2) : std::string()));
    }
    plan.rows = nextRow - kVanillaRows;
    return log;
}

std::vector<ItemTypeRow> Rows(const Plan& plan) {
    std::vector<ItemTypeRow> out;
    for (const Type& t : plan.types) {
        ItemTypeRow row;
        row.registry = registry::KindName(t.kind);
        row.stringId = t.stringId;
        row.id = t.id;
        row.base = t.baseStringId;
        row.category = CategoryName(t.category);
        if (t.modelKey >= 0) {
            row.model = Hex(static_cast<uint32_t>(t.modelKey), 2) + " `" + t.model + "` as " + ModelEntryName(t.id);
        } else if (t.modelFrom) {
            row.model = "the key of " + t.modelFromStringId;
        } else {
            row.model = "the key of " + t.baseStringId;
        }
        if (t.motionKey >= 0) row.model += "; motion " + Hex(static_cast<uint32_t>(t.motionKey), 2) + " `" + t.motion + "`";
        if (!plan.written) {
            row.rows = "at the game's start";
        } else if (t.record == 0) {
            row.rows = "none: " + t.problem;
        } else {
            row.rows = std::to_string(t.rows.size()) + " (the base's)" + (t.attackCopies ? ", attacks edited" : "");
        }
        row.mod = t.mod;
        out.push_back(std::move(row));
    }
    return out;
}

std::optional<uint32_t> FindRow(const Plan& plan, uint32_t type, uint32_t n) {
    const Type* t = plan.Find(type);
    if (t == nullptr || t->rows.empty()) return std::nullopt;
    return n < t->rows.size() ? t->rows[n] : t->rows.front();
}

}  // namespace mods::item_types
