// The save sanitiser and load repair (runtime/include/mods/sanitiser.h; docs/mod-system-phase4.md G15 and step 6), on
// a fake record and card copy in guest memory:
//   - the runtime's field rows equal projects/opga/tables.toml's [[record_field]] rows;
//   - each field kind with a save_fallback and with none (the empty value, or vanilla:luf without one);
//   - vanilla values untouched (ids, empty values, the high-score sentinels 0x19 and -1);
//   - a foreign value in the card copy (no entry has it) repaired there, with no item;
//   - the card copy sanitised while the live record stays as it was;
//   - restore only where the fallback is still there, not for a mod that is off or an entry that is gone;
//   - the load repair of a foreign value;
//   - the card-stamp mismatch (restored by the same per-field rule, flagged);
//   - repair and restore mirrored into the compare copy (+0x2218) where it holds the same value;
//   - the store's [[sanitised]] items through RenderMod / ParseMod.
#include "memory.h"
#include "mods/extended_record.h"
#include "mods/sanitiser.h"
#include "mods/save_store.h"
#include "system_bridge.h"
#include "hle/audio/ax_internal.h"

#include <toml.hpp>

#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

void SystemBridge::DumpCpuState(const CpuContext*) {}
void ShowRuntimeFatalPopup(std::string_view, std::string_view) noexcept { std::abort(); }
extern "C" void GX_HLE_FIFO_WriteFloat(float) { std::abort(); }
extern "C" void GX_HLE_FIFO_Write32(uint32_t) { std::abort(); }
extern "C" void GX_HLE_FIFO_Write16(uint16_t) { std::abort(); }
extern "C" void GX_HLE_FIFO_Write8(uint8_t) { std::abort(); }

namespace AxDspHle {
std::atomic<uint8_t*> g_mixMem1{nullptr};
std::atomic<uint32_t> g_mixRamSize{0};
}  // namespace AxDspHle

namespace {

namespace er = mods::extended_record;
namespace san = mods::sanitiser;
namespace ss = mods::save_store;

int g_failures = 0;

void Check(bool condition, const std::string& what) {
    if (!condition) {
        ++g_failures;
        std::cerr << "FAIL: " << what << "\n";
    }
}

constexpr uint32_t kRecord = 0x80100000u;
constexpr uint32_t kBuffer = 0x80110000u;
constexpr uint32_t kCopySize = 0x23F0u;

const san::Field& FieldNamed(const char* name) {
    const san::Field* field = san::FindField(name);
    if (field == nullptr) throw std::runtime_error(std::string("no field ") + name);
    return *field;
}

void Zero(uint32_t address, uint32_t size) {
    for (uint32_t i = 0; i < size; ++i) Memory::Write8(address + i, 0);
}

std::vector<uint8_t> Bytes(uint32_t address, uint32_t size) {
    std::vector<uint8_t> out(size);
    for (uint32_t i = 0; i < size; ++i) out[i] = Memory::Read8(address + i);
    return out;
}

// A record with the fresh-save values of the id fields: zeros, empty crew and supports in every captain slot.
void FreshRecord(uint32_t record) {
    Zero(record, kCopySize);
    Memory::Write32(record, er::kRecordSize);
    const san::Field& crew = FieldNamed("adventure.crew");
    const san::Field& supports = FieldNamed("adventure.supports");
    for (uint32_t row = 0; row < 5; ++row) {
        for (uint32_t i = 0; i < crew.count; ++i) san::WriteField(record, crew, row, i, 0x19);
        for (uint32_t i = 0; i < supports.count; ++i) san::WriteField(record, supports, row, i, 0x37);
    }
}

// probe:probe 0x20 (fallback vanilla:luf), probe:nofb 0x21 (none), probe:helper support 0x40 (none), probe:kit support
// 0x41 (fallback support 5); other:other 0x22 of another mod.
void ConfigureEntries() {
    er::ResetForTests();
    er::Config config;
    config.region = 0x80300000u;
    config.routed = {true, true, false};
    config.entries = {
        {er::Key::Character, 0x20, "probe:probe", "probe", 0, false, 0},
        {er::Key::Character, 0x21, "probe:nofb", "probe", 1, false, -1},
        {er::Key::Support, 0x40, "probe:helper", "probe", 1, false, -1},
        {er::Key::Support, 0x41, "probe:kit", "probe", 1, false, 5},
        {er::Key::Character, 0x22, "other:other", "other", 2, false, 3},
    };
    er::Configure(config);
}

std::vector<san::Event> g_events;

void FieldsMatchTables() {
    const toml::value doc = toml::parse(OPGA_TABLES_TOML);
    const auto& rows = doc.at("record_field").as_array();
    Check(rows.size() == san::kFieldCount, "tables.toml has " + std::to_string(rows.size()) + " [[record_field]] rows");
    for (const toml::value& row : rows) {
        const std::string name = row.at("name").as_string();
        const san::Field* field = san::FindField(name);
        Check(field != nullptr, "the runtime has the field " + name);
        if (field == nullptr) continue;
        Check(row.at("key").as_string() == san::FieldKeyName(field->key), name + ": key");
        Check(static_cast<uint32_t>(row.at("offset").as_integer()) == field->offset, name + ": offset");
        Check(static_cast<uint32_t>(row.at("stride").as_integer()) == field->stride, name + ": stride");
        Check(static_cast<uint32_t>(row.at("rows").as_integer()) == field->rows, name + ": rows");
        Check(static_cast<uint32_t>(row.at("count").as_integer()) == field->count, name + ": count");
        Check(static_cast<uint32_t>(row.at("width").as_integer()) == field->width, name + ": width");
        const toml::value& empty = row.at("empty");
        const int64_t want = empty.is_string() ? -1 : empty.as_integer();
        Check(empty.is_string() ? empty.as_string() == "none" : true, name + ": empty is a value or \"none\"");
        Check(want == field->empty, name + ": empty");
    }
}

void SanitiseKinds() {
    ConfigureEntries();
    g_events.clear();
    FreshRecord(kBuffer);
    const san::Field& ranking = FieldNamed("ranking.character");
    const san::Field& password = FieldNamed("password_fighter.character");
    const san::Field& crew = FieldNamed("adventure.crew");
    const san::Field& supports = FieldNamed("adventure.supports");
    const san::Field& position = FieldNamed("adventure.position");
    // Extended ids.
    san::WriteField(kBuffer, ranking, 0, 0, 0x20);    // fallback luf -> 0
    san::WriteField(kBuffer, ranking, 0, 1, 0x21);    // no fallback, no empty -> luf 0
    san::WriteField(kBuffer, password, 0, 0, 0x21);   // -> 0
    san::WriteField(kBuffer, crew, 0, 1, 0x20);       // fallback luf -> 0
    san::WriteField(kBuffer, crew, 1, 2, 0x21);       // no fallback -> empty 0x19
    san::WriteField(kBuffer, supports, 0, 0, 0x40);   // no fallback -> empty 0x37
    san::WriteField(kBuffer, supports, 2, 3, 0x41);   // fallback support 5
    san::WriteField(kBuffer, crew, 4, 7, 0x22);       // another mod's entry, fallback 3
    // Vanilla values.
    san::WriteField(kBuffer, ranking, 1, 0, 0x17);
    san::WriteField(kBuffer, ranking, 1, 1, 0x19);
    san::WriteField(kBuffer, ranking, 1, 2, 0xFFFFFFFFu);
    san::WriteField(kBuffer, password, 1, 0, 0x17);
    san::WriteField(kBuffer, crew, 2, 0, 0x05);
    san::WriteField(kBuffer, supports, 3, 0, 0x35);
    san::WriteField(kBuffer, position, 0, 0, 0xEE);   // no registry: never touched
    // A foreign value no entry has.
    san::WriteField(kBuffer, crew, 3, 4, 0x25);
    const auto items = san::Sanitise(kBuffer);
    Check(san::ReadField(kBuffer, ranking, 0, 0) == 0 && san::ReadField(kBuffer, ranking, 0, 1) == 0, "ranking: fallback and luf");
    Check(san::ReadField(kBuffer, password, 0, 0) == 0, "password: luf");
    Check(san::ReadField(kBuffer, crew, 0, 1) == 0 && san::ReadField(kBuffer, crew, 1, 2) == 0x19, "crew: fallback and empty");
    Check(san::ReadField(kBuffer, supports, 0, 0) == 0x37 && san::ReadField(kBuffer, supports, 2, 3) == 5, "supports: empty and fallback");
    Check(san::ReadField(kBuffer, crew, 4, 7) == 3, "another mod's entry: its fallback");
    Check(san::ReadField(kBuffer, ranking, 1, 0) == 0x17 && san::ReadField(kBuffer, ranking, 1, 1) == 0x19 &&
              san::ReadField(kBuffer, ranking, 1, 2) == 0xFFFFFFFFu && san::ReadField(kBuffer, password, 1, 0) == 0x17 &&
              san::ReadField(kBuffer, crew, 2, 0) == 5 && san::ReadField(kBuffer, supports, 3, 0) == 0x35 &&
              san::ReadField(kBuffer, crew, 0, 0) == 0x19 && san::ReadField(kBuffer, supports, 0, 1) == 0x37,
          "vanilla values are untouched");
    Check(san::ReadField(kBuffer, position, 0, 0) == 0xEE, "adventure.position is not sanitised");
    Check(san::ReadField(kBuffer, crew, 3, 4) == 0x19, "a foreign value in the card copy is repaired there");
    Check(items.size() == 2 && items.count("probe") && items.at("probe").size() == 7 && items.count("other") &&
              items.at("other").size() == 1,
          "7 items for probe, 1 for other, none for the foreign value");
    if (items.count("probe") && !items.at("probe").empty()) {
        const ss::SanitisedField& first = items.at("probe").front();
        Check(first.field == "ranking.character" && first.row == 0 && first.index == 0 && first.value == "probe:probe" &&
                  first.fallback == 0,
              "the first item is ranking row 0 [0] probe:probe -> 0");
    }
    size_t sanitised = 0, onSave = 0;
    for (const san::Event& event : g_events) {
        sanitised += event.kind == san::Event::Kind::Sanitised;
        onSave += event.kind == san::Event::Kind::RepairedOnSave;
    }
    Check(sanitised == 8 && onSave == 1, "8 sanitised events and 1 repaired on save");
    // With no extended id and no foreign value, nothing changes.
    FreshRecord(kBuffer);
    const std::vector<uint8_t> before = Bytes(kBuffer, kCopySize);
    Check(san::Sanitise(kBuffer).empty() && Bytes(kBuffer, kCopySize) == before, "a vanilla record is not changed");
}

void LiveUnchanged() {
    ConfigureEntries();
    FreshRecord(kRecord);
    san::WriteField(kRecord, FieldNamed("adventure.crew"), 0, 1, 0x20);
    san::WriteField(kRecord, FieldNamed("ranking.character"), 0, 0, 0x20);
    const std::vector<uint8_t> live = Bytes(kRecord, kCopySize);
    // CreateSaveBuffer: the copy of the current record.
    for (uint32_t i = 0; i < kCopySize; ++i) Memory::Write8(kBuffer + i, Memory::Read8(kRecord + i));
    san::Sanitise(kBuffer);
    Check(Bytes(kRecord, kCopySize) == live, "the live record is unchanged");
    Check(san::ReadField(kBuffer, FieldNamed("adventure.crew"), 0, 1) == 0, "the card copy is sanitised");
}

ss::Image ImageWith(std::vector<ss::SanitisedField> items, std::optional<uint32_t> sum = std::nullopt, const char* mod = "probe") {
    ss::Image image;
    image.exists = true;
    ss::ModData data;
    data.sanitised = std::move(items);
    data.cardSum = sum;
    image.mods[mod] = std::move(data);
    return image;
}

void RestoreRule() {
    ConfigureEntries();
    g_events.clear();
    const san::Field& crew = FieldNamed("adventure.crew");
    const san::Field& supports = FieldNamed("adventure.supports");
    const san::Field& ranking = FieldNamed("ranking.character");
    FreshRecord(kRecord);
    san::WriteField(kRecord, crew, 0, 1, 0);        // the fallback: restored
    san::WriteField(kRecord, supports, 0, 0, 0x37); // the fallback: restored
    san::WriteField(kRecord, ranking, 0, 0, 4);     // changed since (fallback 0): kept
    // The compare copy as the load functions leave it: equal to the loaded record.
    for (uint32_t i = 0; i < er::kRecordSize; ++i) Memory::Write8(kRecord + er::kRecordSize + i, Memory::Read8(kRecord + i));
    const ss::Image image = ImageWith({{"adventure.crew", 0, 1, "probe:probe", 0},
                                       {"adventure.supports", 0, 0, "probe:helper", 0x37},
                                       {"ranking.character", 0, 0, "probe:probe", 0},
                                       {"adventure.crew", 1, 0, "probe:gone", 0x19},
                                       {"no.such", 0, 0, "probe:probe", 0}});
    const san::RestoreResult result = san::Restore(kRecord, &image, {"probe"}, std::nullopt);
    Check(result.items == 5 && result.restored == 2 && result.notRestored == 3 && !result.stampMismatch,
          "2 of 5 restored (" + std::to_string(result.restored) + ")");
    Check(san::ReadField(kRecord, crew, 0, 1) == 0x20 && san::ReadField(kRecord, supports, 0, 0) == 0x40,
          "the fields that still hold the fallback get the ids back");
    Check(san::ReadField(kRecord, ranking, 0, 0) == 4, "a field changed since keeps its value");
    Check(Bytes(kRecord, er::kRecordSize) == Bytes(kRecord + er::kRecordSize, er::kRecordSize), "the compare copy gets the restores (no unsaved change)");
    Check(san::ReadField(kRecord, crew, 1, 0) == 0x19, "an entry that is gone is not restored");
    // The mod off: nothing.
    FreshRecord(kRecord);
    san::WriteField(kRecord, crew, 0, 1, 0);
    const san::RestoreResult off = san::Restore(kRecord, &image, {}, std::nullopt);
    Check(off.items == 0 && san::ReadField(kRecord, crew, 0, 1) == 0, "a mod that is off restores nothing");
    // An item in another mod's file for an entry of probe is not restored (the entry belongs to its own mod).
    const ss::Image foreign = ImageWith({{"adventure.crew", 0, 1, "probe:probe", 0}}, std::nullopt, "other");
    const san::RestoreResult wrong = san::Restore(kRecord, &foreign, {"other", "probe"}, std::nullopt);
    Check(wrong.restored == 0 && wrong.notRestored == 1, "an item of another mod's entry is not restored");
    // No image: nothing.
    Check(san::Restore(kRecord, nullptr, {"probe"}, std::nullopt).items == 0, "no image, nothing");
}

void StampMismatch() {
    ConfigureEntries();
    const san::Field& crew = FieldNamed("adventure.crew");
    FreshRecord(kRecord);
    san::WriteField(kRecord, crew, 0, 1, 0);
    san::WriteField(kRecord, crew, 0, 2, 7);  // changed elsewhere
    const ss::Image image = ImageWith({{"adventure.crew", 0, 1, "probe:probe", 0}, {"adventure.crew", 0, 2, "probe:nofb", 0x19}}, 0x1111);
    const san::RestoreResult result = san::Restore(kRecord, &image, {"probe"}, 0x2222u);
    Check(result.stampMismatch, "a card written elsewhere is flagged");
    Check(result.restored == 1 && san::ReadField(kRecord, crew, 0, 1) == 0x20 && san::ReadField(kRecord, crew, 0, 2) == 7,
          "the per-field rule still applies");
    const san::RestoreResult same = san::Restore(kRecord, &image, {"probe"}, 0x1111u);
    Check(!same.stampMismatch, "the same stamp is not flagged");
}

void RepairForeign() {
    ConfigureEntries();
    g_events.clear();
    const san::Field& crew = FieldNamed("adventure.crew");
    const san::Field& supports = FieldNamed("adventure.supports");
    const san::Field& password = FieldNamed("password_fighter.character");
    const san::Field& ranking = FieldNamed("ranking.character");
    FreshRecord(kRecord);
    san::WriteField(kRecord, crew, 0, 2, 0x25);
    san::WriteField(kRecord, supports, 1, 0, 0x36);
    san::WriteField(kRecord, password, 2, 0, 0x20);  // an extended id on a card is foreign too
    san::WriteField(kRecord, ranking, 0, 0, 0x19);   // a vanilla sentinel
    san::WriteField(kRecord, crew, 0, 3, 0x17);
    for (uint32_t i = 0; i < er::kRecordSize; ++i) Memory::Write8(kRecord + er::kRecordSize + i, Memory::Read8(kRecord + i));
    Check(san::Repair(kRecord) == 3, "three foreign values repaired");
    Check(Bytes(kRecord, er::kRecordSize) == Bytes(kRecord + er::kRecordSize, er::kRecordSize), "the compare copy gets the repairs");
    Check(san::ReadField(kRecord, crew, 0, 2) == 0x19 && san::ReadField(kRecord, supports, 1, 0) == 0x37 &&
              san::ReadField(kRecord, password, 2, 0) == 0,
          "empty values, and vanilla:luf for a field without one");
    Check(san::ReadField(kRecord, ranking, 0, 0) == 0x19 && san::ReadField(kRecord, crew, 0, 3) == 0x17, "vanilla values stay");
    size_t repaired = 0;
    for (const san::Event& event : g_events) repaired += event.kind == san::Event::Kind::Repaired;
    Check(repaired == 3, "three repair events");
    Check(san::Repair(kRecord) == 0, "a repaired record needs no repair");
}

void StoreText() {
    ss::ModData data;
    data.cardSum = 0x2D499u;
    data.entries["probe:probe"] = ss::EntryData{"character", {{"progress", std::vector<uint8_t>(0x34, 1)}}};
    data.sanitised = {{"adventure.crew", 0, 1, "probe:probe", 0}, {"adventure.supports", 0, 0, "probe:helper", 0x37}};
    const std::string text = ss::RenderMod("probe", data);
    Check(text.find("\n[[sanitised]]\nfield = \"adventure.crew\"\nrow = 0\nindex = 1\nvalue = \"probe:probe\"\nfallback = 0x00000000\n") !=
              std::string::npos,
          "RenderMod writes a [[sanitised]] item");
    ss::ModData back;
    std::string error;
    bool newer = false;
    Check(ss::ParseMod(text, back, error, newer), "ParseMod reads it back: " + error);
    Check(back.sanitised == data.sanitised && back.entries == data.entries, "the items round-trip");
    Check(!ss::ParseMod("[format]\nversion = 1\n[[sanitised]]\nfield = \"x\"\n", back, error, newer), "an incomplete item is refused");
    ss::ModData only;
    only.sanitised = data.sanitised;
    Check(!only.Empty(), "a mod with only sanitised fields is not empty");
}

}  // namespace

int main() {
    try {
        Memory::Init(Memory::Config::GameCubeDefaults());
        san::SetSink([](const san::Event& event) { g_events.push_back(event); });
        FieldsMatchTables();
        SanitiseKinds();
        LiveUnchanged();
        RestoreRule();
        StampMismatch();
        RepairForeign();
        StoreText();
        san::ResetForTests();
        er::ResetForTests();
        Memory::Reset();
    } catch (const std::exception& error) {
        std::cerr << "FAIL: threw " << error.what() << "\n";
        return 1;
    }
    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::printf("sanitiser tests passed\n");
    return 0;
}
