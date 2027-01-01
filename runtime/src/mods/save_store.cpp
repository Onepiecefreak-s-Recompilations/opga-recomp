// The mod save store (runtime/include/mods/save_store.h; docs/mod-system-phase4.md G14 and step 5).
#include "mods/save_store.h"

#include "mods/file_replace.h"

#include <toml.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <system_error>

namespace mods::save_store {
namespace {

namespace fs = std::filesystem;
using TomlValue = toml::ordered_value;

std::string Hex32(uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08X", value);
    return text;
}

std::string HexBytes(const std::vector<uint8_t>& bytes) {
    static const char kDigits[] = "0123456789ABCDEF";
    std::string text;
    text.reserve(bytes.size() * 2);
    for (uint8_t b : bytes) {
        text.push_back(kDigits[b >> 4]);
        text.push_back(kDigits[b & 0xF]);
    }
    return text;
}

bool ParseHexBytes(const std::string& text, std::vector<uint8_t>& out) {
    if (text.size() % 2 != 0) return false;
    auto nibble = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        return -1;
    };
    out.clear();
    for (size_t i = 0; i < text.size(); i += 2) {
        const int hi = nibble(text[i]), lo = nibble(text[i + 1]);
        if (hi < 0 || lo < 0) return false;
        out.push_back(static_cast<uint8_t>(hi << 4 | lo));
    }
    return true;
}

// A TOML basic string.
std::string Quote(const std::string& text) {
    std::string out = "\"";
    for (const char c : text) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\t') out += "\\t";
        else if (u < 0x20 || u == 0x7F) {
            char escaped[8];
            std::snprintf(escaped, sizeof(escaped), "\\u%04X", u);
            out += escaped;
        } else out.push_back(c);
    }
    return out + "\"";
}

// A number as TOML: an integer when it is one (within 2^53), else a float with enough digits to read back.
std::string NumberText(double value) {
    if (std::isfinite(value) && value == std::floor(value) && std::fabs(value) < 9007199254740992.0) {
        char text[32];
        std::snprintf(text, sizeof(text), "%lld", static_cast<long long>(value));
        return text;
    }
    if (std::isnan(value)) return "nan";
    if (std::isinf(value)) return value > 0 ? "inf" : "-inf";
    char text[40];
    std::snprintf(text, sizeof(text), "%.17g", value);
    std::string out = text;
    if (out.find_first_of(".eE") == std::string::npos) out += ".0";
    return out;
}

std::optional<TomlValue> ParseToml(const std::string& text, std::string& error) {
    std::istringstream stream{text};
    auto parsed = toml::try_parse<toml::ordered_type_config>(stream, "store");
    if (parsed.is_err()) {
        const auto& errors = parsed.unwrap_err();
        error = "not valid TOML";
        if (!errors.empty()) {
            std::string title = errors.front().title();
            if (title.rfind("[error] ", 0) == 0) title.erase(0, 8);
            error += ": " + title;
        }
        return std::nullopt;
    }
    return parsed.unwrap();
}

// [format] version: 1 ok, higher -> newer, anything else an error.
bool CheckFormat(const TomlValue& doc, std::string& error, bool& newer) {
    newer = false;
    if (!doc.is_table() || !doc.contains("format") || !doc.at("format").is_table() ||
        !doc.at("format").contains("version") || !doc.at("format").at("version").is_integer()) {
        error = "no [format] version";
        return false;
    }
    const int64_t version = doc.at("format").at("version").as_integer();
    if (version > kFormatVersion) {
        newer = true;
        error = "format " + std::to_string(version) + " is newer than this runtime's " + std::to_string(kFormatVersion);
        return false;
    }
    if (version < 1) {
        error = "format " + std::to_string(version) + " is not valid";
        return false;
    }
    return true;
}

std::optional<uint32_t> Word(const TomlValue& table, const char* key) {
    if (!table.is_table() || !table.contains(key) || !table.at(key).is_integer()) return std::nullopt;
    const int64_t value = table.at(key).as_integer();
    if (value < 0 || value > 0xFFFFFFFFll) return std::nullopt;
    return static_cast<uint32_t>(value);
}

bool ReadFile(const fs::path& file, std::string& text) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return false;
    std::ostringstream buffer;
    buffer << in.rdbuf();
    text = buffer.str();
    return true;
}

bool WriteFile(const fs::path& file, const std::string& text, std::string& error) {
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    if (!out) {
        error = "cannot write " + file.string();
        return false;
    }
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    out.close();
    if (!out) {
        error = "cannot write " + file.string();
        return false;
    }
    return true;
}

bool IsModFileName(const std::string& stem) {
    if (stem.empty() || stem == "store" || stem == "ids") return false;
    for (const char c : stem) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
    }
    return true;
}

uint32_t BigEndian32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) << 24 | static_cast<uint32_t>(p[1]) << 16 | static_cast<uint32_t>(p[2]) << 8 | p[3];
}

// The stamp of a card data write or read that covers the checksum and the size word.
std::optional<Stamp> StampOf(const CardEvent& event) {
    if (event.data == nullptr || event.offset > kDataGanb || event.offset + event.length < kDataRecordSize + 4) {
        return std::nullopt;
    }
    const uint8_t* ganb = event.data + (kDataGanb - event.offset);
    if (ganb[0] != 'G' || ganb[1] != 'A' || ganb[2] != 'N' || ganb[3] != 'B') return std::nullopt;
    return Stamp{BigEndian32(event.data + (kDataSum - event.offset)), BigEndian32(event.data + (kDataRecordSize - event.offset))};
}

std::string SlotName(int chan) { return chan == 0 ? "Card A" : "Card B"; }

}  // namespace

fs::path Folder(const fs::path& userData, int slot, const std::string& stem) {
    return userData / "USA" / "ModSaves" / SlotName(slot) / stem;
}

std::string RenderMod(const std::string& modId, const ModData& data) {
    std::string text = "# Mod save store: what " + modId +
                       " keeps of this save (docs/mod-system-phase4.md G14). Written by the runtime after a successful "
                       "card write; the card's GCI holds only vanilla values.\n";
    text += "[format]\nversion = " + std::to_string(kFormatVersion) + "\n";
    if (data.cardSum) text += "\n[card]\nsum = " + Hex32(*data.cardSum) + "\n";
    for (const auto& [stringId, entry] : data.entries) {
        text += "\n[entries." + Quote(stringId) + "]\nregistry = " + Quote(entry.registry) + "\n";
        for (const auto& [name, bytes] : entry.blocks) text += name + " = " + Quote(HexBytes(bytes)) + "\n";
    }
    if (!data.costumes.empty()) {
        text += "\n[costumes]\n";
        for (const auto& [costume, owned] : data.costumes) text += Quote(costume) + " = " + (owned ? "true" : "false") + "\n";
    }
    if (!data.save.empty()) {
        text += "\n[save]\n";
        for (const auto& [key, value] : data.save) {
            text += Quote(key) + " = ";
            if (const bool* flag = std::get_if<bool>(&value)) text += *flag ? "true" : "false";
            else if (const double* number = std::get_if<double>(&value)) text += NumberText(*number);
            else text += Quote(std::get<std::string>(value));
            text += "\n";
        }
    }
    for (const SanitisedField& field : data.sanitised) {
        text += "\n[[sanitised]]\nfield = " + Quote(field.field) + "\nrow = " + std::to_string(field.row) + "\nindex = " +
                std::to_string(field.index) + "\nvalue = " + Quote(field.value) + "\nfallback = " + Hex32(field.fallback) + "\n";
    }
    return text;
}

std::string RenderStore(const Stamp& stamp, const std::vector<std::string>& files) {
    std::string text = "# Mod save store of this card file (docs/mod-system-phase4.md G14): the card copy it belongs to and "
                       "the mod files written with it.\n";
    text += "[format]\nversion = " + std::to_string(kFormatVersion) + "\n\n[card]\nsum = " + Hex32(stamp.sum) +
            "\nsize = " + Hex32(stamp.size) + "\n\n[mods]\nfiles = [";
    for (size_t i = 0; i < files.size(); ++i) text += (i ? ", " : "") + Quote(files[i]);
    return text + "]\n";
}

bool ParseMod(const std::string& text, ModData& out, std::string& error, bool& newer) {
    newer = false;
    out = ModData{};
    const std::optional<TomlValue> doc = ParseToml(text, error);
    if (!doc) return false;
    if (!CheckFormat(*doc, error, newer)) return false;
    if (doc->contains("card")) out.cardSum = Word(doc->at("card"), "sum");
    for (const auto& [key, value] : doc->as_table()) {
        if (key != "format" && key != "card" && key != "entries" && key != "costumes" && key != "save" &&
            key != "sanitised") {
            error = "unknown table [" + key + "]";
            return false;
        }
    }
    if (doc->contains("entries")) {
        const TomlValue& entries = doc->at("entries");
        if (!entries.is_table()) {
            error = "[entries] is not a table";
            return false;
        }
        for (const auto& [stringId, value] : entries.as_table()) {
            if (!value.is_table() || !value.contains("registry") || !value.at("registry").is_string()) {
                error = "entry " + stringId + " has no registry";
                return false;
            }
            EntryData entry;
            entry.registry = value.at("registry").as_string();
            for (const auto& [name, block] : value.as_table()) {
                if (name == "registry") continue;
                std::vector<uint8_t> bytes;
                if (!block.is_string() || !ParseHexBytes(block.as_string(), bytes)) {
                    error = "entry " + stringId + " block " + name + " is not hex bytes";
                    return false;
                }
                entry.blocks[name] = std::move(bytes);
            }
            out.entries[stringId] = std::move(entry);
        }
    }
    if (doc->contains("costumes")) {
        if (!doc->at("costumes").is_table()) {
            error = "[costumes] is not a table";
            return false;
        }
        for (const auto& [costume, value] : doc->at("costumes").as_table()) {
            if (!value.is_boolean()) {
                error = "costume " + costume + " is not true / false";
                return false;
            }
            out.costumes[costume] = value.as_boolean();
        }
    }
    if (doc->contains("save")) {
        if (!doc->at("save").is_table()) {
            error = "[save] is not a table";
            return false;
        }
        for (const auto& [key, value] : doc->at("save").as_table()) {
            if (value.is_boolean()) out.save[key] = value.as_boolean();
            else if (value.is_integer()) out.save[key] = static_cast<double>(value.as_integer());
            else if (value.is_floating()) out.save[key] = value.as_floating();
            else if (value.is_string()) out.save[key] = value.as_string();
            else {
                error = "save key " + key + " is not a boolean, number or string";
                return false;
            }
        }
    }
    if (doc->contains("sanitised")) {
        const TomlValue& list = doc->at("sanitised");
        if (!list.is_array()) {
            error = "sanitised is not an array of tables";
            return false;
        }
        for (const TomlValue& item : list.as_array()) {
            SanitisedField field;
            const std::optional<uint32_t> row = Word(item, "row"), index = Word(item, "index"), fallback = Word(item, "fallback");
            if (!item.is_table() || !item.contains("field") || !item.at("field").is_string() || !item.contains("value") ||
                !item.at("value").is_string() || !row || !index || !fallback) {
                error = "a [[sanitised]] item needs field, row, index, value and fallback";
                return false;
            }
            field.field = item.at("field").as_string();
            field.row = *row;
            field.index = *index;
            field.value = item.at("value").as_string();
            field.fallback = *fallback;
            out.sanitised.push_back(std::move(field));
        }
    }
    return true;
}

bool ParseStore(const std::string& text, Stamp& out, std::string& error, bool& newer) {
    newer = false;
    const std::optional<TomlValue> doc = ParseToml(text, error);
    if (!doc) return false;
    if (!CheckFormat(*doc, error, newer)) return false;
    const std::optional<uint32_t> sum = doc->contains("card") ? Word(doc->at("card"), "sum") : std::nullopt;
    const std::optional<uint32_t> size = doc->contains("card") ? Word(doc->at("card"), "size") : std::nullopt;
    if (!sum || !size) {
        error = "no [card] sum / size";
        return false;
    }
    out = Stamp{*sum, *size};
    return true;
}

Image Read(const fs::path& folder) {
    Image image;
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) return image;
    std::string text, error;
    bool newer = false;
    if (ReadFile(folder / kStoreFileName, text)) {
        image.exists = true;
        Stamp stamp;
        if (ParseStore(text, stamp, error, newer)) {
            image.stamp = stamp;
        } else {
            image.readOnly = true;
            image.problems.push_back(std::string(kStoreFileName) + ": " + error);
        }
    }
    std::vector<fs::path> files;
    for (const fs::directory_entry& entry : fs::directory_iterator(folder, ec)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".toml") continue;
        if (!IsModFileName(entry.path().stem().string())) continue;
        files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    for (const fs::path& file : files) {
        if (!ReadFile(file, text)) continue;
        ModData data;
        if (ParseMod(text, data, error, newer)) {
            image.mods[file.stem().string()] = std::move(data);
        } else {
            image.readOnly = true;
            image.problems.push_back(file.filename().string() + ": " + error);
        }
    }
    return image;
}

bool Commit(const fs::path& folder, const Image& image, const Stamp& stamp, const std::vector<std::string>& write,
            const std::optional<std::string>& idMapText, const CommitOptions& options, std::string& error) {
    std::error_code ec;
    fs::create_directories(folder, ec);
    if (ec) {
        error = "cannot create " + folder.string() + ": " + ec.message();
        return false;
    }
    // Every file into its .tmp first; then the renames, store.toml last.
    std::vector<std::pair<fs::path, fs::path>> renames;
    auto stage = [&](const fs::path& file, const std::string& text) {
        const fs::path temp = fs::path(file).concat(".tmp");
        if (!WriteFile(temp, text, error)) return false;
        renames.emplace_back(temp, file);
        return true;
    };
    std::vector<std::string> files;
    for (const std::string& mod : write) {
        const auto found = image.mods.find(mod);
        if (found == image.mods.end()) continue;
        if (!stage(folder / (mod + ".toml"), RenderMod(mod, found->second))) return false;
        files.push_back(mod);
    }
    if (idMapText && !stage(folder / kIdMapCopyName, *idMapText)) return false;
    // store.toml lists every mod file the folder holds after the commit (the kept ones of mods that are off too).
    std::vector<std::string> listed;
    for (const auto& [mod, data] : image.mods) listed.push_back(mod);
    if (!stage(folder / kStoreFileName, RenderStore(stamp, listed))) return false;
    if (options.failBeforeRename) {
        error = "interrupted before the renames (test)";
        return false;
    }
    for (const auto& [temp, file] : renames) {
        files::RenameOver(temp, file, ec);
        if (ec) {
            fs::remove(temp, ec);
            error = "cannot rename " + temp.string() + " to " + file.string() + ": " + ec.message();
            return false;
        }
    }
    return true;
}

// -------------------------------------------------------------------------------------------------------- Store

void Store::Configure(fs::path userData, std::vector<std::string> modsOn, fs::path idMapFile) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    userData_ = std::move(userData);
    modsOn_ = std::move(modsOn);
    idMapFile_ = std::move(idMapFile);
    images_.clear();
    noted_.clear();
    pending_.reset();
    source_ = Source{};
}

void Store::SetSinks(Sink log, Sink note, Sink error) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    log_ = std::move(log);
    note_ = std::move(note);
    error_ = std::move(error);
}

bool Store::Enabled() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return !userData_.empty();
}

void Store::Log(const std::string& line) const {
    if (log_) log_(line);
}
void Store::Note(const std::string& line) const {
    Log(line);
    if (note_) note_(line);
}
void Store::Error(const std::string& line) const {
    Log(line);
    if (error_) error_(line);
}

Image& Store::ImageOf(int chan, const std::string& stem) {
    const std::string key = std::to_string(chan) + "/" + stem;
    auto found = images_.find(key);
    if (found != images_.end()) return found->second;
    Image image = Read(Folder(userData_, chan, stem));
    for (const std::string& problem : image.problems) {
        Error("[mods] save store " + SlotName(chan) + "/" + stem + ": " + problem + "; the folder is read-only");
    }
    return images_.emplace(key, std::move(image)).first->second;
}

void Store::Snapshot(std::map<std::string, ModData> entries) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::map<std::string, ModData> snapshot;
    for (const std::string& mod : modsOn_) {
        ModData data;
        if (auto found = entries.find(mod); found != entries.end()) {
            data.entries = std::move(found->second.entries);
            data.sanitised = std::move(found->second.sanitised);
        }
        if (auto values = values_.find(mod); values != values_.end()) {
            data.save = values->second.save;
            data.costumes = values->second.costumes;
        }
        snapshot[mod] = std::move(data);
    }
    pending_ = std::move(snapshot);
}

bool Store::HasPending() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return pending_.has_value();
}

void Store::CardRead(const CardEvent& event) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (event.result != 0) return;
    source_.chan = event.chan;
    source_.stem = event.stem;
    const std::optional<Stamp> stamp = StampOf(event);
    if (stamp) source_.sum = stamp->sum;
    else if (event.offset == 0) source_.sum.reset();
}

void Store::CardWrite(const CardEvent& event) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (!pending_) return;
    std::map<std::string, ModData> snapshot = std::move(*pending_);
    pending_.reset();
    if (event.result != 0) {
        Log("[mods] save store: the card write of " + SlotName(event.chan) + "/" + event.stem + " failed (result " +
            std::to_string(event.result) + "); the snapshot is dropped, the store is unchanged");
        return;
    }
    source_.chan = event.chan;
    source_.stem = event.stem;
    const std::optional<Stamp> stamp = StampOf(event);
    source_.sum = stamp ? std::optional<uint32_t>(stamp->sum) : std::nullopt;
    if (event.chan != 0) {
        Log("[mods] save store: a write of slot B is not kept (Card B is read-only)");
        return;
    }
    if (userData_.empty()) return;
    Image& image = ImageOf(event.chan, event.stem);
    // The mods that are on get the snapshot; an entry the snapshot lacks (no longer declared) keeps its section; the
    // files of mods that are off stay as they are.
    std::vector<std::string> write;
    for (auto& [mod, data] : snapshot) {
        auto found = image.mods.find(mod);
        if (data.Empty() && found == image.mods.end()) continue;
        ModData merged = found != image.mods.end() ? found->second : ModData{};
        for (auto& [stringId, entry] : data.entries) merged.entries[stringId] = std::move(entry);
        merged.save = std::move(data.save);
        merged.sanitised = std::move(data.sanitised);  // the fields of this card copy (none: the card holds no fallback)
        merged.costumes = std::move(data.costumes);
        merged.cardSum = stamp ? std::optional<uint32_t>(stamp->sum) : std::nullopt;
        if (image.readOnly) continue;
        image.mods[mod] = std::move(merged);
        write.push_back(mod);
    }
    const std::string folderName = SlotName(event.chan) + "/" + event.stem;
    if (image.readOnly) {
        Error("[mods] save store " + folderName + " is read-only; this save's mod data is not kept");
        return;
    }
    if (write.empty()) {
        Log("[mods] save store: nothing to keep for " + folderName + " (no mod that is on has save data)");
        return;
    }
    std::optional<std::string> idMap;
    if (!idMapFile_.empty()) {
        std::string text;
        if (ReadFile(idMapFile_, text)) idMap = std::move(text);
    }
    const Stamp written = stamp ? *stamp : Stamp{};
    std::string error;
    if (!Commit(Folder(userData_, event.chan, event.stem), image, written, write, idMap, commitOptions_, error)) {
        Error("[mods] save store " + folderName + ": not written: " + error);
        images_.erase(std::to_string(event.chan) + "/" + event.stem);  // read again from what the disk holds
        return;
    }
    image.exists = true;
    image.stamp = written;
    ++commits_;
    std::string mods;
    for (const std::string& mod : write) mods += (mods.empty() ? "" : ", ") + mod + ".toml";
    Log("[mods] save store: written " + folderName + " (" + mods + "; card sum " + Hex32(written.sum) + ")");
}

const Image* Store::Loaded() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (userData_.empty() || source_.chan < 0 || source_.stem.empty()) return nullptr;
    Image& image = ImageOf(source_.chan, source_.stem);
    const std::string folderName = SlotName(source_.chan) + "/" + source_.stem;
    // The live values of the mods that are on: those of slot A's save (a slot B load fills record 1 only, for the
    // unlocks both records share; vault entities/save-record "Unlocks count from both records").
    if (source_.chan == 0) values_.clear();
    for (const std::string& mod : modsOn_) {
        auto found = image.mods.find(mod);
        if (found == image.mods.end()) continue;
        if (source_.chan == 0) values_[mod] = Values{found->second.save, found->second.costumes};
        if (source_.sum && found->second.cardSum && *found->second.cardSum != *source_.sum) {
            Note("[mods] save store " + folderName + ": " + mod + ".toml was written with another card copy (sum " +
                 Hex32(*found->second.cardSum) + ", the card's " + Hex32(*source_.sum) + "); loaded anyway");
        }
    }
    if (noted_.insert(folderName).second) {
        for (const auto& [mod, data] : image.mods) {
            if (std::find(modsOn_.begin(), modsOn_.end(), mod) != modsOn_.end()) continue;
            Note("[mods] save store " + folderName + ": " + mod + ".toml kept, not loaded (the mod is off or missing)");
        }
    }
    return &image;
}

std::string Store::LoadedFolderName() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return source_.chan < 0 ? std::string() : SlotName(source_.chan) + "/" + source_.stem;
}

std::optional<uint32_t> Store::LoadedSum() const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    return source_.sum;
}

std::optional<Value> Store::Get(const std::string& mod, const std::string& key) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    const auto values = values_.find(mod);
    if (values == values_.end()) return std::nullopt;
    const auto found = values->second.save.find(key);
    if (found == values->second.save.end()) return std::nullopt;
    return found->second;
}

void Store::Set(const std::string& mod, const std::string& key, std::optional<Value> value) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    if (value) values_[mod].save[key] = std::move(*value);
    else if (auto values = values_.find(mod); values != values_.end()) values->second.save.erase(key);
}

std::vector<std::string> Store::Keys(const std::string& mod) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    std::vector<std::string> keys;
    if (const auto values = values_.find(mod); values != values_.end()) {
        for (const auto& [key, value] : values->second.save) keys.push_back(key);
    }
    return keys;
}

std::optional<bool> Store::CostumeOwned(const std::string& mod, const std::string& costume) const {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    const auto values = values_.find(mod);
    if (values == values_.end()) return std::nullopt;
    const auto found = values->second.costumes.find(costume);
    if (found == values->second.costumes.end()) return std::nullopt;
    return found->second;
}

void Store::SetCostumeOwned(const std::string& mod, const std::string& costume, bool owned) {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    values_[mod].costumes[costume] = owned;
}

void Store::Reset() {
    std::lock_guard<std::recursive_mutex> lock(mutex_);
    userData_.clear();
    idMapFile_.clear();
    modsOn_.clear();
    images_.clear();
    noted_.clear();
    pending_.reset();
    source_ = Source{};
    values_.clear();
    log_ = nullptr;
    note_ = nullptr;
    error_ = nullptr;
    commitOptions_ = CommitOptions{};
    commits_ = 0;
}

Store& Live() {
    static Store store;
    return store;
}

}  // namespace mods::save_store
