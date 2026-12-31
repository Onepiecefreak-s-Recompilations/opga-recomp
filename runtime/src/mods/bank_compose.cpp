// .nxd bank slots (runtime/include/mods/bank_compose.h; docs/mod-system-phase2.md step 4).
#include "mods/bank_compose.h"

#include "mods/cache_file.h"
#include "mods/fsm_writer.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>

namespace mods {
namespace {

namespace fs = std::filesystem;

std::string BankHex(uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llX", static_cast<unsigned long long>(value));
    return text;
}

bool BankEndsWithPac(std::string_view name) {
    if (name.size() < 4) return false;
    const std::string tail = fsm::GameLower(name.substr(name.size() - 4));
    return tail == ".pac";
}

bool BankReadRange(const fs::path& path, uint64_t offset, size_t length, std::vector<uint8_t>& out) {
    out.assign(length, 0);
    std::ifstream file(path, std::ios::binary);
    if (!file) return false;
    file.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    if (!file) return false;
    file.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(length));
    return file.gcount() == static_cast<std::streamsize>(length);
}

// A slot as the layers leave it.
struct BankSlot {
    enum class Kind { Base, Mod, Rebuilt };
    Kind kind = Kind::Base;
    size_t layer = 0;
    fs::path host;  // Mod: the mod's file; Rebuilt: the cache file (when `cached`)
    uint64_t size = 0;
    std::string owner;  // "vanilla", the base's mod, or the mod whose file or pack edit it is
    std::shared_ptr<const std::vector<uint8_t>> blob;  // Rebuilt
    bool cached = false;
};

}  // namespace

const BankSpec* FindBank(std::string_view path) {
    for (const BankSpec& bank : kBanks) {
        if (path == bank.path) return &bank;
    }
    return nullptr;
}

std::optional<BankSlotName> ParseBankSlotName(std::string_view name) {
    if (!BankEndsWithPac(name)) return std::nullopt;
    const std::string_view stem = name.substr(0, name.size() - 4);
    if (stem.empty()) return std::nullopt;
    if (stem.front() == '+') {
        if (stem.size() < 2) return std::nullopt;
        return BankSlotName{true, 0};
    }
    const std::optional<uint32_t> index = ParseBankSlotFolder(stem);
    if (!index) return std::nullopt;
    return BankSlotName{false, *index};
}

std::optional<uint32_t> ParseBankSlotFolder(std::string_view name) {
    if (name.empty() || name.size() > 9) return std::nullopt;
    uint32_t value = 0;
    for (const char c : name) {
        if (c < '0' || c > '9') return std::nullopt;
        value = value * 10 + static_cast<uint32_t>(c - '0');
    }
    return value;
}

BankComposeResult ComposeBank(const BankComposeInput& input) {
    BankComposeResult result;
    if (!input.bank) return result;
    const BankSpec& bank = *input.bank;
    const std::string key = bank.path;
    const std::string shown = "files/" + input.archive + "/" + key + "/";
    const std::string first = !input.files.empty()   ? input.ids[input.files.front().layer]
                              : !input.edits.empty() ? input.edits.front().layer.id
                                                     : std::string();
    const auto label = [&](uint64_t slot) { return "/" + key + "#" + std::to_string(slot); };

    // 1. The base bank and its slot count.
    const uint64_t slotSize = bank.slotSize;
    if (input.baseOwner == "vanilla") {
        if (input.baseSize != slotSize * bank.slots) {
            result.report.push_back(
                {ReportLine::Level::Error, first,
                 input.archive + ":/" + key + " has " + std::to_string(input.baseSize) + " bytes, not " +
                     std::to_string(bank.slots) + " slots of " + BankHex(slotSize) +
                     " (another disc?); its slot edits are not applied"});
            return result;
        }
    } else if (input.baseSize == 0 || input.baseSize % slotSize != 0) {
        result.report.push_back({ReportLine::Level::Error, first,
                                 "the whole " + key + " of mod '" + input.baseOwner + "' has " +
                                     std::to_string(input.baseSize) + " bytes, not a multiple of the slot size " +
                                     BankHex(slotSize) + "; the slot edits of /" + key + " are not applied"});
        return result;
    }
    const uint64_t baseSlots = input.baseSize / slotSize;
    if (baseSlots > 0xFFFFFFFFull) return result;
    std::vector<BankSlot> slots(static_cast<size_t>(baseSlots));
    for (BankSlot& slot : slots) slot.owner = input.baseOwner;
    result.baseSlots = static_cast<uint32_t>(baseSlots);
    bool changed = false;
    const auto note = [&](size_t layer) {
        result.lastLayer = std::max<int64_t>(result.lastLayer, static_cast<int64_t>(layer));
        changed = true;
    };

    // 2. Slot files, per mod: <slot>.pac by index, then +<name>.pac by name.
    std::set<size_t> warnedLayers;
    for (size_t at = 0; at < input.files.size();) {
        const size_t layer = input.files[at].layer;
        size_t end = at;
        while (end < input.files.size() && input.files[end].layer == layer) ++end;
        const std::string& id = input.ids[layer];
        if (layer < input.minLayer) {
            result.report.push_back({ReportLine::Level::Warning, id,
                                     shown + " is not applied: mod '" + input.baseOwner +
                                         "', later in the load order, replaces the whole /" + key});
            at = end;
            continue;
        }
        struct Named {
            const BankSlotFile* file;
            BankSlotName name;
        };
        std::vector<Named> indexed, appended;
        for (size_t i = at; i < end; ++i) {
            const BankSlotFile& file = input.files[i];
            const std::optional<BankSlotName> name = ParseBankSlotName(file.name);
            if (!name) {
                result.report.push_back({ReportLine::Level::Warning, id,
                                         shown + file.name +
                                             ": not a slot file (<slot>.pac with a decimal slot, or +<name>.pac to "
                                             "append) (skipped)"});
                continue;
            }
            (name->append ? appended : indexed).push_back({&file, *name});
        }
        std::stable_sort(indexed.begin(), indexed.end(),
                         [](const Named& a, const Named& b) { return a.name.index < b.name.index; });
        std::vector<Named> order = indexed;
        order.insert(order.end(), appended.begin(), appended.end());
        std::map<uint32_t, std::string> taken;  // slot -> the file of this mod that named it
        for (const Named& named : order) {
            const BankSlotFile& file = *named.file;
            const std::string where = shown + file.name;
            if (!named.name.append) {
                const auto earlier = taken.find(named.name.index);
                if (earlier != taken.end()) {
                    result.report.push_back({ReportLine::Level::Error, id,
                                             where + " and " + earlier->second + " of the same mod name slot " +
                                                 std::to_string(named.name.index) + " (" + file.name + " skipped)"});
                    continue;
                }
            }
            if (file.size == 0) {
                result.report.push_back({ReportLine::Level::Error, id, where + " is empty (skipped)"});
                continue;
            }
            if (file.size > slotSize) {
                result.report.push_back({ReportLine::Level::Error, id,
                                         where + " has " + std::to_string(file.size) + " bytes, more than the slot size " +
                                             BankHex(slotSize) + " of /" + key + " (skipped)"});
                continue;
            }
            std::vector<uint8_t> head;
            const size_t headSize = static_cast<size_t>(std::min<uint64_t>(file.size, fsm::kHeaderSize));
            std::string why;
            if (!BankReadRange(file.host, 0, headSize, head)) {
                result.report.push_back({ReportLine::Level::Error, id, where + " cannot be read (skipped)"});
                continue;
            }
            const std::optional<fsm::Header> header = fsm::ParseHeader(head.data(), head.size(), &why);
            if (!header || header->TableStart() + header->tableSize > file.size) {
                result.report.push_back({ReportLine::Level::Error, id,
                                         where + " is not an FSM_v1.2 pack (" +
                                             (header ? std::string("its node table runs past the file") : why) +
                                             ") (skipped)"});
                continue;
            }
            uint64_t index = named.name.index;
            if (named.name.append) {
                index = slots.size();
            } else if (index > slots.size()) {
                result.report.push_back({ReportLine::Level::Warning, id,
                                         where + ": slot " + std::to_string(index) + " is past the end of /" + key +
                                             " (" + std::to_string(slots.size()) +
                                             " slots; append with slot = the count or +<name>.pac, gaps are not "
                                             "allowed) (skipped)"});
                continue;
            }
            if (index > 0xFFFFFFFEull) continue;
            const bool append = index == slots.size();
            if (append) slots.emplace_back();
            BankSlot& slot = slots[static_cast<size_t>(index)];
            ArchiveEntry entry{input.archive, "/" + key, id, append ? std::string() : slot.owner};
            entry.slot = static_cast<int64_t>(index);
            entry.file = file.name;
            result.entries.push_back(std::move(entry));
            slot = {BankSlot::Kind::Mod, layer, file.host, file.size, id, nullptr, false};
            taken[static_cast<uint32_t>(index)] = file.name;
            note(layer);
        }
        at = end;
    }

    // 3. Pack edits of slots, per slot in load order, over the slot as the files/ layers left it.
    std::map<uint32_t, std::vector<const BankSlotEdit*>> bySlot;
    for (const BankSlotEdit& edit : input.edits) bySlot[edit.slot].push_back(&edit);
    for (const auto& [index, edits] : bySlot) {
        const std::string pack = label(index);
        if (index >= slots.size()) {
            for (const BankSlotEdit* edit : edits) {
                result.report.push_back({ReportLine::Level::Warning, edit->layer.id,
                                         edit->layer.file.shown + ": /" + key + " has no slot " + std::to_string(index) +
                                             " (" + std::to_string(slots.size()) + " slots) (skipped)"});
            }
            continue;
        }
        BankSlot& slot = slots[index];
        PackBuildInput build;
        build.archive = input.archive;
        build.pack = pack;
        build.baseOwner = slot.owner;
        bool read = false;
        if (slot.kind == BankSlot::Kind::Mod) {
            if (auto bytes = cache::ReadWhole(slot.host)) {
                build.base = std::move(*bytes);
                read = true;
            }
        } else {
            read = BankReadRange(input.baseHost, input.baseOffset + uint64_t{index} * slotSize,
                                 static_cast<size_t>(slotSize), build.base);
        }
        if (!read) {
            result.report.push_back({ReportLine::Level::Error, edits.front()->layer.id,
                                     "cannot read slot " + std::to_string(index) + " of /" + key +
                                         " for its pack edits (not applied)"});
            continue;
        }
        const size_t minLayer = std::max(input.minLayer, slot.kind == BankSlot::Kind::Mod ? slot.layer : size_t{0});
        for (const BankSlotEdit* edit : edits) {
            if (edit->layer.layer < minLayer) {
                const bool whole = slot.kind != BankSlot::Kind::Mod || edit->layer.layer < input.minLayer;
                result.report.push_back({ReportLine::Level::Warning, edit->layer.id,
                                         edit->layer.file.shown + " is not applied: mod '" +
                                             (whole ? input.baseOwner : slot.owner) +
                                             "', later in the load order, replaces " +
                                             (whole ? "the whole /" + key : "slot " + std::to_string(index) + " of /" + key)});
                continue;
            }
            build.layers.push_back(edit->layer);
        }
        if (build.layers.empty()) continue;
        PackBuildResult built = BuildPack(build);
        for (ReportLine& line : built.report) result.report.push_back(std::move(line));
        if (!built.bytes) continue;
        const std::string lastId = input.ids[static_cast<size_t>(built.lastLayer)];
        if (built.bytes->size() > slotSize) {
            result.report.push_back({ReportLine::Level::Error, lastId,
                                     "the rebuilt pack of slot " + std::to_string(index) + " of /" + key + " has " +
                                         std::to_string(built.bytes->size()) + " bytes, more than the slot size " +
                                         BankHex(slotSize) + " (its pack edits are not applied)"});
            continue;
        }
        BankSlot rebuilt;
        rebuilt.kind = BankSlot::Kind::Rebuilt;
        rebuilt.layer = static_cast<size_t>(built.lastLayer);
        rebuilt.size = built.bytes->size();
        rebuilt.owner = lastId;
        rebuilt.blob = std::make_shared<const std::vector<uint8_t>>(std::move(*built.bytes));
        const char* stored = "kept in memory";
        if (!input.cacheDirectory.empty()) {
            const fs::path packPath =
                input.cacheDirectory / kModPacksFolder / fs::path(key) / (std::to_string(index) + ".pac");
            const fs::path stampPath = fs::path(packPath).concat(".stamp");
            const std::string stamp = cache::StampText(
                "Slot " + std::to_string(index) + " of /" + key + " of " + input.archive +
                    " rebuilt from the pack edits of this set (runtime/src/mods/bank_compose.cpp).",
                "A start that builds other bytes (writer, disc, mod files or pack.toml changed) writes both files again.",
                kBankWriterVersion, input.stampBase, input.stampBaseSize, *rebuilt.blob, "pack");
            switch (cache::StoreStamped(packPath, stampPath, *rebuilt.blob, stamp)) {
            case cache::Stored::Reused: stored = "reused from the set's cache"; break;
            case cache::Stored::Written: stored = "written to the set's cache"; break;
            case cache::Stored::Failed:
                result.report.push_back({ReportLine::Level::Warning, "",
                                         "cannot write " + cache::Utf8(packPath) +
                                             "; the rebuilt slot is served from memory"});
                break;
            }
            if (std::string_view(stored) != "kept in memory") {
                rebuilt.host = packPath;
                rebuilt.cached = true;
            }
        }
        ArchiveEntry entry{input.archive, "/" + key, lastId, slot.owner};
        entry.slot = index;
        entry.file = "pack.toml";
        result.entries.push_back(std::move(entry));
        for (PackEdit& edit : built.edits) result.packEdits.push_back(std::move(edit));
        std::string ids;
        for (const std::string& id : built.mods) ids += (ids.empty() ? "" : ", ") + id;
        result.report.push_back({ReportLine::Level::Note, "",
                                 input.archive + ": slot " + std::to_string(index) + " of /" + key +
                                     " rebuilt from the pack.toml of " + ids + ": " +
                                     std::to_string(built.edits.size()) + " entry operation(s), " +
                                     std::to_string(rebuilt.size) + " bytes (was " + std::to_string(build.base.size()) +
                                     "); " + stored});
        slot = std::move(rebuilt);
        ++result.rebuilt;
        note(slot.layer);
    }
    if (!changed) return result;

    // 4. The parts: runs of base slots, then each changed slot (its own bytes; the rest of the slot is a gap of zeros).
    if (uint64_t{slots.size()} * slotSize > 0xFFFFFFFFull) {
        result.report.push_back({ReportLine::Level::Error, result.lastLayer >= 0 ? input.ids[static_cast<size_t>(result.lastLayer)] : first,
                                 "/" + key + " would have " + std::to_string(slots.size()) + " slots of " +
                                     BankHex(slotSize) + ", 4 GiB or more; its slot edits are not applied"});
        result.entries.clear();
        result.packEdits.clear();
        result.lastLayer = -1;
        return result;
    }
    for (size_t i = 0; i < slots.size();) {
        const BankSlot& slot = slots[i];
        const uint64_t offset = uint64_t{i} * slotSize;
        if (slot.kind == BankSlot::Kind::Base) {
            size_t end = i;
            while (end < slots.size() && slots[end].kind == BankSlot::Kind::Base) ++end;
            BankPart part;
            part.offset = offset;
            part.length = uint64_t{end - i} * slotSize;
            part.from = BankPart::From::Base;
            part.sourceOffset = offset;
            result.parts.push_back(std::move(part));
            i = end;
            continue;
        }
        BankPart part;
        part.offset = offset;
        part.length = slot.size;
        part.layer = static_cast<int64_t>(slot.layer);
        part.label = label(i);
        if (slot.kind == BankSlot::Kind::Mod) {
            part.from = BankPart::From::Mod;
            part.host = slot.host;
        } else if (slot.cached) {
            part.from = BankPart::From::Cache;
            part.host = slot.host;
        } else {
            part.from = BankPart::From::Memory;
            part.blob = slot.blob;
        }
        result.parts.push_back(std::move(part));
        ++i;
    }
    for (const ArchiveEntry& entry : result.entries) {
        if (entry.file == "pack.toml") continue;
        (entry.over.empty() ? result.appended : result.replaced) += 1;
    }
    result.slots = static_cast<uint32_t>(slots.size());
    result.size = uint64_t{slots.size()} * slotSize;
    result.composed = true;
    result.report.push_back({ReportLine::Level::Note, "",
                             input.archive + ": /" + key + " slots composed: " + std::to_string(result.replaced) +
                                 " replaced, " + std::to_string(result.appended) + " appended, " +
                                 std::to_string(result.rebuilt) + " rebuilt from pack.toml; " +
                                 std::to_string(result.slots) + " slots of " + BankHex(slotSize) + " (was " +
                                 std::to_string(result.baseSlots) + "), " + std::to_string(result.size) + " bytes"});
    return result;
}

}  // namespace mods
