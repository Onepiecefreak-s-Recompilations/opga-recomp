// The sound service's cues, their ADX and the cue registry (runtime/include/mods/sound_service.h). Pure C++ on the file
// system; the guest calls of Play are the Player the runtime sets (mods/sound_play.cpp).
#include "mods/sound_service.h"

#include "mods/adx_encoder.h"
#include "mods/cache_file.h"

#include <toml.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <set>
#include <sstream>
#include <system_error>

namespace mods::sound {
namespace {

namespace fs = std::filesystem;
using TomlValue = toml::ordered_value;

fs::path Utf8Path(const std::string& text) { return fs::path(std::u8string(text.begin(), text.end())); }

int ValueLine(const TomlValue& value) {
    const toml::source_location where = value.location();
    return where.is_ok() ? static_cast<int>(where.first_line_number()) : 0;
}

std::string At(const std::string& shown, int line) { return line > 0 ? shown + ":" + std::to_string(line) : shown; }

std::string Hex4(uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%04X", value);
    return text;
}

bool ValidId(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    for (char c : id) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-')) return false;
    }
    return true;
}

// The stream ids the mods' cues own (StreamKind): 0 none, else Kind + 1. 0x8000-0xBFFF.
std::array<std::atomic<uint8_t>, 0x4000>& StreamKinds() {
    static std::array<std::atomic<uint8_t>, 0x4000> kinds{};
    return kinds;
}

class CueParser {
public:
    CueParser(const std::string& shown, const std::string& mod, const fs::path& folder, std::vector<ReportLine>& report)
        : shown_(shown), mod_(mod), folder_(folder), report_(report) {}

    void Error(int line, const std::string& text) {
        report_.push_back({ReportLine::Level::Error, mod_, At(shown_, line) + ": " + text});
    }
    void Warning(int line, const std::string& text) {
        report_.push_back({ReportLine::Level::Warning, mod_, At(shown_, line) + ": " + text});
    }

    std::optional<Cue> Parse(const TomlValue& row) {
        const int line = ValueLine(row);
        if (!row.is_table()) {
            Error(line, "a cue must be a [[cue]] table (dropped)");
            return std::nullopt;
        }
        Cue cue;
        cue.mod = mod_;
        cue.where = shown_;
        static const std::set<std::string> kKnown = {"id", "kind", "file", "stream", "game_sound", "volume",
                                                     "loop", "loop_start", "loop_end"};
        for (const auto& [key, value] : row.as_table()) {
            if (kKnown.count(key) == 0) Warning(ValueLine(value), "unknown key '" + key + "' (ignored)");
        }
        if (!row.contains("id") || !row.at("id").is_string() || !ValidId(row.at("id").as_string())) {
            Error(line, "a cue needs id = \"<name>\" of a-z, 0-9, '_', '.', '-' (dropped)");
            return std::nullopt;
        }
        cue.name = row.at("id").as_string();
        const std::string named = "cue '" + cue.name + "'";
        if (!row.contains("kind") || !row.at("kind").is_string()) {
            Error(line, named + ": kind = \"music\", \"effect\" or \"voice\" is required (dropped)");
            return std::nullopt;
        }
        const std::string kind = row.at("kind").as_string();
        if (kind == "music") cue.kind = Kind::Music;
        else if (kind == "effect") cue.kind = Kind::Effect;
        else if (kind == "voice") cue.kind = Kind::Voice;
        else {
            Error(ValueLine(row.at("kind")), named + ": kind '" + kind + "' is not music, effect or voice (dropped)");
            return std::nullopt;
        }
        const int sources = (row.contains("file") ? 1 : 0) + (row.contains("stream") ? 1 : 0) +
                            (row.contains("game_sound") ? 1 : 0);
        if (sources != 1) {
            Error(line, named + ": exactly one of file, stream and game_sound is needed (dropped)");
            return std::nullopt;
        }
        if (row.contains("file")) {
            const TomlValue& file = row.at("file");
            if (!file.is_string() || file.as_string().empty()) {
                Error(ValueLine(file), named + ": file must be the name of a WAV next to the .toml (dropped)");
                return std::nullopt;
            }
            const fs::path relative = Utf8Path(file.as_string());
            if (relative.is_absolute() || relative.has_root_name()) {
                Error(ValueLine(file), named + ": file must be relative to " + std::string(kSoundsFolder) + "/ (dropped)");
                return std::nullopt;
            }
            for (const fs::path& part : relative) {
                if (part == "..") {
                    Error(ValueLine(file), named + ": file may not leave " + std::string(kSoundsFolder) + "/ (dropped)");
                    return std::nullopt;
                }
            }
            cue.source = Source::File;
            cue.file = folder_ / relative;
            std::error_code ec;
            if (!fs::is_regular_file(cue.file, ec)) {
                Error(ValueLine(file), named + ": " + file.as_string() + " does not exist (dropped)");
                return std::nullopt;
            }
        } else if (row.contains("stream")) {
            const TomlValue& stream = row.at("stream");
            cue.source = Source::Stream;
            if (stream.is_integer()) {
                const int64_t id = stream.as_integer();
                if (id < 0x8000 || id > 0xBFFF) {
                    Error(ValueLine(stream), named + ": stream " + std::to_string(id) +
                                                 " is not a disc stream id (0x8000-0x9FFF oga_bgm.afs, 0xA000-0xBFFF "
                                                 "eventeng.afs; dropped)");
                    return std::nullopt;
                }
                cue.stream = static_cast<uint32_t>(id);
            } else if (stream.is_string()) {
                vanillaName_ = stream.as_string();
            } else {
                Error(ValueLine(stream), named + ": stream must be a stream id or \"vanilla:<name>\" (dropped)");
                return std::nullopt;
            }
        } else {
            const TomlValue& id = row.at("game_sound");
            if (!id.is_integer() || id.as_integer() < 0 || id.as_integer() >= 0x4000) {
                Error(ValueLine(id), named + ": game_sound must be a MusyX game sound id below 0x4000 (dropped)");
                return std::nullopt;
            }
            cue.source = Source::GameSound;
            cue.gameSound = static_cast<uint32_t>(id.as_integer());
            if (cue.kind == Kind::Music) {
                Error(ValueLine(id), named + ": a game sound cannot be music (its kind is effect or voice; dropped)");
                return std::nullopt;
            }
        }
        if (row.contains("volume")) {
            const TomlValue& v = row.at("volume");
            const double volume = v.is_floating() ? v.as_floating() : v.is_integer() ? static_cast<double>(v.as_integer()) : -1.0;
            if (volume < 0.0 || volume > 4.0) {
                Error(ValueLine(v), named + ": volume must be a number from 0.0 to 4.0 (dropped)");
                return std::nullopt;
            }
            if (cue.source != Source::File) Warning(ValueLine(v), named + ": volume applies to file cues only (ignored)");
            else cue.volume = volume;
        }
        if (row.contains("loop")) {
            const TomlValue& v = row.at("loop");
            if (!v.is_boolean()) {
                Error(ValueLine(v), named + ": loop must be true or false (dropped)");
                return std::nullopt;
            }
            if (cue.source != Source::File) Warning(ValueLine(v), named + ": loop applies to file cues only (ignored)");
            else cue.loop = v.as_boolean();
        }
        for (const char* key : {"loop_start", "loop_end"}) {
            if (!row.contains(key)) continue;
            const TomlValue& v = row.at(key);
            const double seconds = v.is_floating() ? v.as_floating() : v.is_integer() ? static_cast<double>(v.as_integer()) : -1.0;
            if (seconds < 0.0) {
                Error(ValueLine(v), named + ": " + key + " must be a time in seconds, 0 or more (dropped)");
                return std::nullopt;
            }
            if (!cue.loop) {
                Warning(ValueLine(v), named + ": " + key + " without loop = true (ignored)");
                continue;
            }
            (std::string(key) == "loop_start" ? cue.loopStart : cue.loopEnd) = seconds;
        }
        if (cue.loop && cue.loopEnd != 0.0 && cue.loopEnd <= cue.loopStart) {
            Error(line, named + ": loop_end must come after loop_start (dropped)");
            return std::nullopt;
        }
        return cue;
    }

    std::string TakeVanillaName() {
        std::string name;
        name.swap(vanillaName_);
        return name;
    }

private:
    std::string shown_, mod_;
    fs::path folder_;
    std::vector<ReportLine>& report_;
    std::string vanillaName_;
};

std::string StampFor(const Cue& cue, uint64_t wavSize, int64_t wavTime, const std::vector<uint8_t>& adx) {
    std::ostringstream text;
    text << "# Cache of the sound service (runtime/include/mods/sound_service.h): the ADX of cue " << cue.Id() << ".\n"
         << "# Written by the runtime; deleting it makes the runtime encode the WAV again.\n"
         << "encoder = " << kSoundCacheVersion << "\n"
         << "wav_size = " << wavSize << "\n"
         << "wav_time = " << wavTime << "\n"
         << "kind = \"" << KindName(cue.kind) << "\"\n"
         << "volume = " << cue.volume << "\n"
         << "loop = " << (cue.loop ? "true" : "false") << "\n"
         << "loop_start = " << cue.loopStart << "\n"
         << "loop_end = " << cue.loopEnd << "\n"
         << "adx_size = " << adx.size() << "\n"
         << "adx_fnv = \"" << cache::Hex16(cache::Fnv1a64(adx)) << "\"\n";
    return text.str();
}

// The stamp's fields without the ADX lines, to compare before encoding.
std::string StampKey(const std::string& stamp) {
    std::string key;
    std::istringstream lines(stamp);
    std::string line;
    while (std::getline(lines, line)) {
        if (line.rfind("adx_", 0) == 0 || line.rfind("#", 0) == 0) continue;
        key += line + "\n";
    }
    return key;
}

std::string ReadText(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream text;
    if (file) text << file.rdbuf();
    return text.str();
}

std::string Seconds(double seconds) {
    char text[32];
    std::snprintf(text, sizeof text, "%.2f s", seconds);
    return text;
}

}  // namespace

const char* KindName(Kind kind) {
    switch (kind) {
    case Kind::Music: return "music";
    case Kind::Effect: return "effect";
    case Kind::Voice: return "voice";
    }
    return "?";
}

const char* SourceName(Source source) {
    switch (source) {
    case Source::File: return "file";
    case Source::Stream: return "stream";
    case Source::GameSound: return "game sound";
    }
    return "?";
}

std::vector<Cue> CollectCues(const fs::path& modPath, const std::string& mod, std::vector<ReportLine>& report) {
    std::vector<Cue> cues;
    const fs::path folder = modPath / Utf8Path(kSoundsFolder);
    std::error_code ec;
    if (!fs::is_directory(folder, ec)) return cues;
    std::vector<fs::path> files;
    for (fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end;
         it.increment(ec)) {
        std::error_code kindEc;
        if (it->is_regular_file(kindEc) && it->path().extension() == ".toml") files.push_back(it->path());
    }
    std::sort(files.begin(), files.end());
    for (const fs::path& file : files) {
        const std::string shown = std::string(kSoundsFolder) + "/" + cache::Utf8(file.filename());
        std::istringstream stream{ReadText(file)};
        auto parsed = toml::try_parse<toml::ordered_type_config>(stream, shown);
        if (parsed.is_err()) {
            for (const toml::error_info& error : parsed.unwrap_err()) {
                int line = 0;
                if (!error.locations().empty() && error.locations().front().first.is_ok()) {
                    line = static_cast<int>(error.locations().front().first.first_line_number());
                }
                std::string message = error.title();
                if (message.rfind("[error] ", 0) == 0) message.erase(0, 8);
                report.push_back({ReportLine::Level::Error, mod, At(shown, line) + ": not valid TOML: " + message +
                                                                     " (no cues from this file)"});
            }
            continue;
        }
        const TomlValue& root = parsed.unwrap();
        for (const auto& [key, value] : root.as_table()) {
            if (key == "cue") continue;
            report.push_back({ReportLine::Level::Warning, mod,
                              At(shown, ValueLine(value)) + ": unknown key '" + key + "' (ignored; cues are [[cue]] rows)"});
        }
        if (!root.contains("cue")) continue;
        const TomlValue& rows = root.at("cue");
        if (!rows.is_array()) {
            report.push_back({ReportLine::Level::Error, mod,
                              At(shown, ValueLine(rows)) + ": cue must be a list of [[cue]] tables (no cues)"});
            continue;
        }
        CueParser parser(shown, mod, folder, report);
        for (const TomlValue& row : rows.as_array()) {
            std::optional<Cue> cue = parser.Parse(row);
            if (!cue) continue;
            const std::string vanilla = parser.TakeVanillaName();
            if (!vanilla.empty()) {
                // Resolved when the registry loads (it knows the vanilla names); kept as the entry name for now.
                cue->entryName = vanilla;
            }
            cues.push_back(std::move(*cue));
        }
    }
    return cues;
}

std::string EntryName(const Cue& cue) {
    std::string name = cue.name + ".adx";
    bool printable = name.size() <= 31;
    for (char c : name) printable = printable && c >= 0x20 && c < 0x7F;
    if (printable) return name;
    const std::string id = cue.Id();
    const uint64_t hash = cache::Fnv1a64(std::vector<uint8_t>(id.begin(), id.end()));
    return "snd_" + cache::Hex16(hash).substr(0, 12) + ".adx";
}

// ------------------------------------------------------------------------------------------------------ the registry

void Registry::Load(std::vector<Cue> cues, std::vector<ReportLine>& report) {
    cues_.clear();
    vanillaCues_.clear();
    std::set<std::string> ids;
    for (Cue& cue : cues) {
        if (!ids.insert(cue.Id()).second) {
            report.push_back({ReportLine::Level::Error, cue.mod,
                              cue.where + ": cue '" + cue.name + "' is defined again (the first stays)"});
            continue;
        }
        if (cue.source == Source::Stream && cue.stream == 0) {
            // stream = "vanilla:<name>" (CollectCues kept the text in entryName).
            const std::string text = cue.entryName;
            cue.entryName.clear();
            const std::string prefix = "vanilla:";
            std::optional<uint32_t> id;
            if (text.rfind(prefix, 0) == 0 && vanilla_) id = vanilla_(std::string_view(text).substr(prefix.size()));
            if (!id) {
                report.push_back({ReportLine::Level::Error, cue.mod,
                                  cue.where + ": cue '" + cue.name + "': stream '" + text +
                                      "' is neither a stream id nor a name of the bgm id namespace (\"vanilla:<name>\"; "
                                      "dropped)"});
                continue;
            }
            cue.stream = *id;
        }
        if (cue.source == Source::Stream && cue.kind == Kind::Music && (cue.stream < 0x8000 || cue.stream > 0x9FFF)) {
            report.push_back({ReportLine::Level::Warning, cue.mod,
                              cue.where + ": cue '" + cue.name + "': a music cue on " + Hex4(cue.stream) +
                                  ", an eventeng.afs clip (one channel; stage.music refuses it)"});
        }
        cues_.push_back(std::move(cue));
    }
}

void Registry::Prepare(const fs::path& setDirectory, std::vector<ReportLine>& report) {
    std::vector<Cue> kept;
    for (Cue& cue : cues_) {
        if (cue.source != Source::File) {
            kept.push_back(std::move(cue));
            continue;
        }
        const std::string named = cue.where + ": cue '" + cue.name + "'";
        if (setDirectory.empty()) {
            report.push_back({ReportLine::Level::Warning, cue.mod,
                              named + ": no set cache folder to encode into (the user data folder is not known; "
                                      "dropped)"});
            continue;
        }
        cue.archive = cue.kind == Kind::Music ? "oga_bgm.afs" : "eventeng.afs";
        cue.entryName = EntryName(cue);
        const fs::path folder = setDirectory / "sounds" / Utf8Path(cue.mod);
        cue.adx = folder / Utf8Path(cue.name + ".adx");
        const fs::path stampPath = folder / Utf8Path(cue.name + ".stamp");
        std::error_code ec;
        const uint64_t wavSize = fs::file_size(cue.file, ec);
        int64_t wavTime = 0;
        if (!ec) {
            const auto time = fs::last_write_time(cue.file, ec);
            if (!ec) wavTime = static_cast<int64_t>(time.time_since_epoch().count());
        }
        // A stamp with the same fields and an ADX of its size and hash: kept.
        const std::string onDisk = ReadText(stampPath);
        if (!onDisk.empty() && StampKey(onDisk) == StampKey(StampFor(cue, wavSize, wavTime, {}))) {
            if (const auto bytes = cache::ReadWhole(cue.adx)) {
                if (onDisk == StampFor(cue, wavSize, wavTime, *bytes) && bytes->size() >= 0x10) {
                    cue.cached = true;
                    cue.adxBytes = bytes->size();
                    cue.samples = (uint32_t{(*bytes)[0xC]} << 24) | (uint32_t{(*bytes)[0xD]} << 16) |
                                  (uint32_t{(*bytes)[0xE]} << 8) | (*bytes)[0xF];
                    kept.push_back(std::move(cue));
                    continue;
                }
            }
        }
        std::string error;
        std::optional<Pcm> pcm = ReadWavFile(cue.file, &error);
        if (!pcm) {
            report.push_back({ReportLine::Level::Error, cue.mod,
                              named + ": " + cache::Utf8(cue.file.filename()) + ": " + error + " (dropped)"});
            continue;
        }
        Pcm ready = Remix(Resample(*pcm, kAdxRate), cue.Channels());
        ApplyGain(ready, cue.volume);
        AdxLoop loop;
        if (cue.loop) {
            loop.on = true;
            loop.start = static_cast<uint64_t>(std::llround(cue.loopStart * kAdxRate));
            loop.end = static_cast<uint64_t>(std::llround(cue.loopEnd * kAdxRate));
        }
        const std::vector<uint8_t> adx = EncodeAdx(ready, loop);
        const cache::Stored stored = cache::StoreStamped(cue.adx, stampPath, adx, StampFor(cue, wavSize, wavTime, adx));
        if (stored == cache::Stored::Failed) {
            report.push_back({ReportLine::Level::Error, cue.mod,
                              named + ": cannot write " + cache::Utf8(cue.adx) + " (dropped)"});
            continue;
        }
        cue.adxBytes = adx.size();
        cue.samples = static_cast<uint32_t>(ready.Frames());
        cue.cached = stored == cache::Stored::Reused;
        kept.push_back(std::move(cue));
    }
    cues_ = std::move(kept);
}

std::vector<AfsExtraFile> Registry::AfsFiles(const std::string& archive, const std::string& mod) const {
    std::vector<AfsExtraFile> files;
    for (const Cue& cue : cues_) {
        if (cue.source != Source::File || cue.mod != mod || cue.archive != archive || cue.adx.empty()) continue;
        files.push_back({cue.entryName, cue.adx, cue.where + " cue '" + cue.name + "'"});
    }
    return files;
}

std::vector<std::string> Registry::Archives() const {
    std::vector<std::string> archives;
    for (const Cue& cue : cues_) {
        if (cue.source != Source::File || cue.adx.empty()) continue;
        if (std::find(archives.begin(), archives.end(), cue.archive) == archives.end()) archives.push_back(cue.archive);
    }
    return archives;
}

void Registry::Resolve(const std::vector<ArchiveEntry>& entries) {
    for (Cue& cue : cues_) {
        if (cue.source != Source::File) continue;
        for (const ArchiveEntry& entry : entries) {
            if (entry.archive == cue.archive && entry.mod == cue.mod && entry.path == cue.entryName && entry.over.empty()) {
                cue.index = entry.index;
                cue.stream = entry.streamId;
            }
        }
        if (cue.stream >= 0x8000 && cue.stream < 0xC000) {
            StreamKinds()[cue.stream - 0x8000].store(static_cast<uint8_t>(static_cast<int>(cue.kind) + 1),
                                                     std::memory_order_release);
        }
    }
}

const Cue* Registry::Find(const std::string& caller, std::string_view text, std::string* why) const {
    const auto fail = [&](const std::string& reason) -> const Cue* {
        if (why) *why = reason;
        return nullptr;
    };
    const size_t colon = text.find(':');
    const std::string mod = colon == std::string_view::npos ? caller : std::string(text.substr(0, colon));
    const std::string name = std::string(colon == std::string_view::npos ? text : text.substr(colon + 1));
    if (mod == "vanilla") {
        if (const auto known = vanillaCues_.find(name); known != vanillaCues_.end()) return &known->second;
        const std::optional<uint32_t> id = vanilla_ ? vanilla_(name) : std::nullopt;
        if (!id) return fail("'" + std::string(text) + "' is not a name of the bgm id namespace");
        Cue cue;
        cue.mod = "vanilla";
        cue.name = name;
        cue.source = Source::Stream;
        cue.stream = *id;
        cue.kind = *id < 0xA000 ? Kind::Music : Kind::Voice;
        cue.where = "the bgm id namespace";
        return &vanillaCues_.emplace(name, std::move(cue)).first->second;
    }
    for (const Cue& cue : cues_) {
        if (cue.mod == mod && cue.name == name) return &cue;
    }
    if (colon == std::string_view::npos) {
        return fail("mod '" + caller + "' has no cue '" + name + "' (another mod's cue is '<mod>:<cue>')");
    }
    return fail("no cue '" + std::string(text) + "'");
}

std::optional<uint32_t> Registry::MusicStream(const std::string& caller, std::string_view text, std::string* why) const {
    const Cue* cue = Find(caller, text, why);
    if (cue == nullptr) return std::nullopt;
    if (cue->kind != Kind::Music || cue->source == Source::GameSound) {
        if (why) *why = "cue '" + cue->Id() + "' is not music (" + KindName(cue->kind) + ")";
        return std::nullopt;
    }
    if (cue->stream < 0x8000 || cue->stream > 0x9FFF) {
        if (why) {
            *why = cue->stream == 0 ? "cue '" + cue->Id() + "' has no stream (its archive was not composed)"
                                    : "cue '" + cue->Id() + "' is " + Hex4(cue->stream) + ", not an oga_bgm.afs stream";
        }
        return std::nullopt;
    }
    return cue->stream;
}

PlayResult Registry::Play(const Cue& cue) const {
    PlayResult result;
    const uint32_t id = cue.source == Source::GameSound ? cue.gameSound : cue.stream;
    if (cue.source != Source::GameSound && id == 0) {
        result.why = "cue '" + cue.Id() + "' has no stream (its archive was not composed; see the mods report)";
        return result;
    }
    if (cue.kind == Kind::Music && cue.source != Source::GameSound) {
        if (!player_.lsStreamPlay) {
            result.why = "no player";
            return result;
        }
        const uint32_t slot = player_.lsStreamPlay(id, 2, -1);
        result.slot = slot;
        result.slotIndex = slot != 0 && player_.slotIndex ? player_.slotIndex(slot) : -1;
        result.state = slot != 0 ? PlayResult::State::Playing : PlayResult::State::Busy;
        if (slot == 0) result.why = "no free two-channel stream slot (LsStream::Play 80232FC0 returned 0)";
        return result;
    }
    if (!player_.soundPlay) {
        result.why = "no player";
        return result;
    }
    uint32_t handle[3] = {0, 0, 0};
    const uint32_t ok = player_.soundPlay(id, handle);
    result.slot = handle[1];
    result.voice = handle[2];
    result.slotIndex = handle[1] != 0 && player_.slotIndex ? player_.slotIndex(handle[1]) : -1;
    result.state = ok != 0 ? PlayResult::State::Playing : PlayResult::State::Busy;
    if (ok == 0) {
        result.why = cue.source == Source::GameSound
                         ? "Sound::Play 80231A20 returned 0 (the sound's group is not loaded, or no voice was free)"
                         : "no free one-channel stream slot (Sound::Play 80231A20 returned 0)";
    }
    return result;
}

std::vector<SoundRow> Registry::Rows() const {
    std::vector<SoundRow> rows;
    for (const Cue& cue : cues_) {
        SoundRow row;
        row.cue = cue.Id();
        row.kind = KindName(cue.kind);
        switch (cue.source) {
        case Source::File:
            row.source = cue.where + ": " + cache::Utf8(cue.file.filename()) + " (" +
                         Seconds(static_cast<double>(cue.samples) / kAdxRate) + ", " + std::to_string(cue.adxBytes) +
                         " bytes of ADX, " + (cue.cached ? "cached" : "encoded") + (cue.loop ? ", loops" : "") + ")";
            row.archive = cue.archive;
            row.index = cue.index;
            row.id = cue.stream;
            break;
        case Source::Stream:
            row.source = cue.where + ": stream " + Hex4(cue.stream);
            row.archive = cue.stream < 0xA000 ? "oga_bgm.afs" : "eventeng.afs";
            row.index = static_cast<int64_t>(cue.stream - (cue.stream < 0xA000 ? 0x8000u : 0xA000u));
            row.id = cue.stream;
            break;
        case Source::GameSound:
            row.source = cue.where + ": game sound " + Hex4(cue.gameSound);
            row.id = cue.gameSound;
            break;
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

void Registry::Clear() {
    for (const Cue& cue : cues_) {
        if (cue.source == Source::File && cue.stream >= 0x8000 && cue.stream < 0xC000) {
            StreamKinds()[cue.stream - 0x8000].store(0, std::memory_order_release);
        }
    }
    cues_.clear();
    vanillaCues_.clear();
}

Registry& Live() {
    static Registry registry;
    return registry;
}

std::optional<Kind> StreamKind(uint16_t id) {
    if (id < 0x8000 || id >= 0xC000) return std::nullopt;
    const uint8_t kind = StreamKinds()[id - 0x8000u].load(std::memory_order_acquire);
    if (kind == 0) return std::nullopt;
    return static_cast<Kind>(kind - 1);
}

}  // namespace mods::sound
