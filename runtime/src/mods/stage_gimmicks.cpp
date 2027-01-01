// Gimmicks: mod callbacks on stage object types (mods/stage_gimmicks.h; docs/mod-system-phase5.md H9, step 5): the
// gimmick files, the four provider points and their script bindings, the registration after a stage's slot 0 Load and
// the thunks' dispatch.
#include "mods/stage_gimmicks.h"

#include "mods/script_bindings.h"
#include "mods/stage_slots.h"
#include "mods/thunks.h"

#include <toml.hpp>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <system_error>

namespace mods::stage_gimmicks {

namespace {

namespace fs = std::filesystem;
using TomlValue = toml::ordered_value;

constexpr const char* kCallbackNames[kCallbacks] = {"init", "exit", "update", "draw"};
constexpr const char* kPointNames[kCallbacks] = {"gimmick.init", "gimmick.exit", "gimmick.update", "gimmick.draw"};

// SetCallbacks 801252F4's three lists: (pointer, count) words, in its search order; only the third pointer is tested
// for null by the game (a count of 0 skips the others).
constexpr uint32_t kLists[3][2] = {{0x803F8728, 0x803F872C}, {0x803F8720, 0x803F8724}, {0x803F8718, 0x803F871C}};
constexpr uint32_t kMaxRows = 0x10000;  // a count past this is not a list (a guard for a stray word)

constexpr uint32_t kObjFlags = 0x00, kObjType = 0x18, kObjX = 0xE0, kObjY = 0xE4, kObjZ = 0xE8, kObjState = 0x350;

InitPoint g_init("gimmick.init");
CallPoint g_calls[3] = {CallPoint("gimmick.exit"), CallPoint("gimmick.update"), CallPoint("gimmick.draw")};

bool Provided(uint32_t callback, const std::string& key) {
    return callback == Init ? g_init.Provided(key) : g_calls[callback - 1].Provided(key);
}

std::vector<std::string> KeysOf(uint32_t callback) {
    return callback == Init ? g_init.Keys() : g_calls[callback - 1].Keys();
}

OwnerId HolderOf(uint32_t callback, const std::string& key) {
    return callback == Init ? g_init.Holder(key) : g_calls[callback - 1].Holder(key);
}

// The registration of a gimmick at the last Load of one of its stages.
struct Registration {
    bool valid = false;
    std::string stage;
    uint32_t id = 0;
    uint32_t row = 0;
    uint32_t was[kCallbacks] = {};
};

struct Entry {
    Gimmick gimmick;
    std::vector<std::pair<std::string, uint32_t>> usable;  // (stage, id) after Check
    uint32_t thunks[kCallbacks] = {};
    Registration live;
    Counts counts;
    std::set<uint32_t> objects;
};

struct State {
    std::mutex mutex;
    std::vector<Entry> entries;
    bool checked = false;
    std::vector<uint32_t> taken;
    std::set<std::string> reported;  // "<gimmick>|<stage>|<callback>" and "<gimmick>|<stage>|row"
    std::function<void(ReportLine)> sink;
};

State& Live() {
    static State state;
    return state;
}

std::string Hex(uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%X", value);
    return text;
}

std::string Hex8(uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08X", value);
    return text;
}

uint32_t ReadWord(const tables::GuestMemory& memory, uint32_t address, bool* ok = nullptr) {
    uint8_t b[4] = {};
    const bool read = memory.Read(address, b, 4);
    if (ok != nullptr) *ok = read;
    if (!read) return 0;
    return (uint32_t{b[0]} << 24) | (uint32_t{b[1]} << 16) | (uint32_t{b[2]} << 8) | b[3];
}

bool WriteWord(tables::GuestMemory& memory, uint32_t address, uint32_t value) {
    const uint8_t b[4] = {static_cast<uint8_t>(value >> 24), static_cast<uint8_t>(value >> 16),
                          static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value)};
    return memory.Write(address, b, 4);
}

float ReadFloat(const tables::GuestMemory& memory, uint32_t address) {
    const uint32_t bits = ReadWord(memory, address);
    float value = 0;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

void Report(ReportLine line) {
    std::function<void(ReportLine)> sink;
    {
        std::lock_guard<std::mutex> lock(Live().mutex);
        sink = Live().sink;
    }
    if (sink) sink(std::move(line));
}

std::string OwnerText(uint32_t callback, const std::string& key) {
    const OwnerId owner = HolderOf(callback, key);
    return owner.Valid() ? HookHub::Owner(owner).id : std::string("?");
}

// ---- files ----

int ValueLine(const TomlValue& value) {
    const toml::source_location where = value.location();
    return where.is_ok() ? static_cast<int>(where.first_line_number()) : 0;
}

std::string At(const std::string& shown, int line) { return line > 0 ? shown + ":" + std::to_string(line) : shown; }

bool ValidName(const std::string& name) {
    if (name.empty() || name.size() > 64) return false;
    for (const char c : name) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
    }
    return true;
}

std::string Utf8(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::optional<std::string> ReadText(const fs::path& file) {
    std::ifstream stream(file, std::ios::binary);
    if (!stream) return std::nullopt;
    std::ostringstream text;
    text << stream.rdbuf();
    return text.str();
}

// ---- dispatch ----

void RunSaved(uint32_t word, uint32_t callback, const CpuContext& entry, CpuContext* cpu, int64_t* result) {
    if (word == 0) {
        // A null word is skipped by the game; Setup then goes on (init success).
        if (result != nullptr) *result = 1;
        return;
    }
    const uint32_t r3 = detail::CallGame(word, entry);
    if (result != nullptr) *result = static_cast<int32_t>(r3);
    if (cpu != nullptr && callback != Init) cpu->gpr[3] = r3;
}

void Dispatch(size_t index, uint32_t callback, CpuContext* cpu) {
    const CpuContext entry = *cpu;
    State& state = Live();
    tables::GuestMemory& memory = detail::GameMemory();
    Object object;
    Registration live;
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        Entry& e = state.entries[index];
        live = e.live;
        object.gimmick = e.gimmick.key;
        object.type = e.gimmick.type;
    }
    // The stage loaded now: a thunk left in a persistent row while another stage runs calls only the saved word.
    const uint32_t stageMan = ReadWord(memory, kStageManPtr);
    const uint32_t current = stageMan != 0 ? ReadWord(memory, stageMan + 4) : 0xFFFFFFFFu;
    if (!live.valid || current != live.id) {
        int64_t result = 1;
        RunSaved(live.valid ? live.was[callback] : 0, callback, entry, cpu, &result);
        if (callback == Init) cpu->gpr[3] = static_cast<uint32_t>(result);
        return;
    }
    object.stage = live.stage;
    object.object = entry.gpr[3];
    if (callback == Init) object.record = entry.gpr[4];
    object.flags = ReadWord(memory, object.object + kObjFlags);
    object.x = ReadFloat(memory, object.object + kObjX);
    object.y = ReadFloat(memory, object.object + kObjY);
    object.z = ReadFloat(memory, object.object + kObjZ);
    object.state = ReadWord(memory, object.object + kObjState);
    object.cpu = cpu;
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        Entry& e = state.entries[index];
        ++e.counts.calls[callback];
        if (callback == Update && e.objects.insert(object.object).second) e.counts.objects = e.objects.size();
    }
    const auto countVanilla = [&] {
        std::lock_guard<std::mutex> lock(state.mutex);
        ++state.entries[index].counts.vanilla[callback];
    };
    if (callback == Init) {
        const int64_t result = g_init.Call(object.gimmick, object, [&](Object&) -> int64_t {
            countVanilla();
            int64_t answer = 1;
            RunSaved(live.was[Init], Init, entry, cpu, &answer);
            return answer;
        });
        cpu->gpr[3] = static_cast<uint32_t>(result);
        return;
    }
    g_calls[callback - 1].Call(object.gimmick, object, [&](Object&) {
        countVanilla();
        RunSaved(live.was[callback], callback, entry, cpu, nullptr);
    });
    if (callback == Exit) {
        Counts counts;
        {
            std::lock_guard<std::mutex> lock(state.mutex);
            counts = state.entries[index].counts;
        }
        std::string text;
        for (uint32_t c = 0; c < kCallbacks; ++c) {
            text += (c ? ", " : "") + std::string(kCallbackNames[c]) + " " + std::to_string(counts.calls[c]) + "/" +
                    std::to_string(counts.vanilla[c]);
        }
        std::fprintf(stderr, "[gimmicks] exit of %s object 0x%08X (type 0x%X): %s (calls / vanilla), %llu object(s) updated\n",
                     object.gimmick.c_str(), object.object, object.type, text.c_str(),
                     static_cast<unsigned long long>(counts.objects));
        std::fflush(stderr);
    }
}

// The slot 0 listener: the registration after the game's Load, with one log line per written callback.
void OnLoad(const stage_slots::Call& call) {
    for (const Registered& r : Register(detail::GameMemory(), call.stage, call.id)) {
        if (r.row == 0) {
            std::fprintf(stderr, "[gimmicks] %s (%s): %s type 0x%X has no type row (not in the pack's .obj_typ nor the "
                                 "built-in rows); nothing registered\n",
                         r.stage.c_str(), Hex(call.id).c_str(), r.gimmick.c_str(), r.type);
            continue;
        }
        std::fprintf(stderr, "[gimmicks] %s (%s): %s type 0x%X row 0x%08X (list %u): %s thunk 0x%08X (%s)\n",
                     r.stage.c_str(), Hex(call.id).c_str(), r.gimmick.c_str(), r.type, r.row, r.list,
                     kCallbackNames[r.callback], r.thunk,
                     r.was ? ("replaces the stage's " + Hex8(r.was)).c_str()
                           : (IsNewType(r.type) ? "a new type of the pack" : "the type had none"));
    }
    std::fflush(stderr);
}

}  // namespace

const char* CallbackName(uint32_t callback) { return callback < kCallbacks ? kCallbackNames[callback] : nullptr; }
const char* PointName(uint32_t callback) { return callback < kCallbacks ? kPointNames[callback] : nullptr; }

InitPoint& InitHook() { return g_init; }

CallPoint& CallHook(uint32_t callback) {
    if (callback == Init || callback >= kCallbacks) {
        throw std::out_of_range("gimmick callback " + std::to_string(callback) + " is not exit, update or draw");
    }
    return g_calls[callback - 1];
}

bool Declare(Gimmick gimmick, std::string* why) {
    const auto fail = [&](std::string text) {
        if (why != nullptr) *why = std::move(text);
        return false;
    };
    if (gimmick.type == 0 || gimmick.type >= 0xFFFF) {
        return fail("the type " + Hex(gimmick.type) + " is not an object type (1 to 0xFFFE)");
    }
    if (gimmick.stages.empty()) return fail("the gimmick " + gimmick.key + " names no stage");
    std::lock_guard<std::mutex> lock(Live().mutex);
    if (Live().checked) return fail("the gimmick " + gimmick.key + " is declared after the Hook Hub froze");
    for (const Entry& e : Live().entries) {
        if (e.gimmick.key == gimmick.key) return fail("the gimmick " + gimmick.key + " is declared twice (" + e.gimmick.shown + ")");
    }
    Entry entry;
    entry.gimmick = std::move(gimmick);
    Live().entries.push_back(std::move(entry));
    return true;
}

std::vector<Gimmick> ParseFile(std::string_view text, const std::string& shown, const std::string& mod,
                               const std::string& stage, std::vector<ReportLine>& report) {
    std::vector<Gimmick> out;
    const auto error = [&](int line, const std::string& message) {
        report.push_back({ReportLine::Level::Error, mod, At(shown, line) + ": " + message});
    };
    const auto warn = [&](int line, const std::string& message) {
        report.push_back({ReportLine::Level::Warning, mod, At(shown, line) + ": " + message});
    };
    std::istringstream stream{std::string(text)};
    auto parsed = toml::try_parse<toml::ordered_type_config>(stream, shown);
    if (parsed.is_err()) {
        std::string message;
        for (const toml::error_info& e : parsed.unwrap_err()) message += (message.empty() ? "" : "; ") + e.title();
        error(0, "not TOML (" + message + "; file skipped)");
        return out;
    }
    const TomlValue doc = parsed.unwrap();
    std::vector<std::string> stages;
    if (!stage.empty()) stages.push_back(stage);
    for (const auto& [key, value] : doc.as_table()) {
        if (key == "gimmick") continue;
        if (key == "stages") {
            if (!stage.empty()) {
                warn(ValueLine(value), "stages is read only in content/gimmicks/ (this file's stage is " + stage + "; ignored)");
                continue;
            }
            if (!value.is_array()) {
                error(ValueLine(value), "stages must be a list of stage ids (file skipped)");
                return out;
            }
            for (const TomlValue& item : value.as_array()) {
                if (!item.is_string() || item.as_string().find(':') == std::string::npos) {
                    error(ValueLine(item), "a stage is a string id (\"vanilla:brt_a\", \"<mod>:<name>\") (file skipped)");
                    return out;
                }
                stages.push_back(item.as_string());
            }
            continue;
        }
        warn(ValueLine(value), "'" + key + "' is not a key of a gimmick file (ignored)");
    }
    if (stages.empty()) {
        error(0, "no stages = [...] (a file of content/gimmicks/ names the stages its gimmicks run on; file skipped)");
        return out;
    }
    if (!doc.contains("gimmick")) {
        warn(0, "no [[gimmick]] (nothing declared)");
        return out;
    }
    const TomlValue& list = doc.at("gimmick");
    if (!list.is_array()) {
        error(ValueLine(list), "gimmick must be an array of tables ([[gimmick]]) (file skipped)");
        return out;
    }
    std::set<std::string> names;
    for (const TomlValue& item : list.as_array()) {
        const int line = ValueLine(item);
        if (!item.is_table()) {
            error(line, "a [[gimmick]] entry must be a table (skipped)");
            continue;
        }
        Gimmick g;
        g.mod = mod;
        g.stages = stages;
        g.shown = At(shown, line);
        bool ok = true;
        for (const auto& [key, value] : item.as_table()) {
            if (key == "name") {
                if (!value.is_string() || !ValidName(value.as_string())) {
                    error(ValueLine(value), "name must be lower case letters, digits, '_' or '-' (the gimmick is skipped)");
                    ok = false;
                } else {
                    g.key = mod + ":" + value.as_string();
                }
            } else if (key == "type") {
                if (!value.is_integer() || value.as_integer() <= 0 || value.as_integer() >= 0xFFFF) {
                    error(ValueLine(value), "type must be an object type id from 1 to 0xFFFE (the gimmick is skipped)");
                    ok = false;
                } else {
                    g.type = static_cast<uint32_t>(value.as_integer());
                }
            } else {
                warn(ValueLine(value), "'" + key + "' is not a key of a gimmick (ignored; its callbacks are the providers of "
                                                   "gimmick.init / exit / update / draw on its key)");
            }
        }
        if (ok && g.key.empty()) {
            error(line, "a gimmick needs a name (skipped)");
            ok = false;
        }
        if (ok && g.type == 0) {
            error(line, "a gimmick needs a type (skipped)");
            ok = false;
        }
        if (ok && !names.insert(g.key).second) {
            error(line, "the gimmick " + g.key + " is declared twice in this file (the later skipped)");
            ok = false;
        }
        if (ok) out.push_back(std::move(g));
    }
    return out;
}

void CollectMod(const fs::path& modFolder, const std::string& mod, std::vector<ReportLine>& report) {
    std::vector<std::pair<fs::path, std::pair<std::string, std::string>>> files;  // (file, (shown, stage))
    std::error_code ec;
    const fs::path stagesFolder = modFolder / "content" / "stages";
    if (fs::is_directory(stagesFolder, ec)) {
        for (const fs::directory_entry& item : fs::directory_iterator(stagesFolder, ec)) {
            if (!item.is_directory(ec)) continue;
            const fs::path file = item.path() / "gimmicks.toml";
            if (!fs::is_regular_file(file, ec)) continue;
            const std::string leaf = Utf8(item.path().filename());
            files.push_back({file, {"content/stages/" + leaf + "/gimmicks.toml", mod + ":" + leaf}});
        }
    }
    const fs::path gimmicksFolder = modFolder / "content" / "gimmicks";
    if (fs::is_directory(gimmicksFolder, ec)) {
        for (const fs::directory_entry& item : fs::directory_iterator(gimmicksFolder, ec)) {
            const std::string leaf = Utf8(item.path().filename());
            if (!item.is_regular_file(ec) || item.path().extension() != ".toml") {
                report.push_back({ReportLine::Level::Warning, mod, "content/gimmicks/" + leaf + ": not a .toml file (ignored)"});
                continue;
            }
            files.push_back({item.path(), {"content/gimmicks/" + leaf, ""}});
        }
    }
    std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) { return a.second.first < b.second.first; });
    for (const auto& [file, where] : files) {
        const std::optional<std::string> text = ReadText(file);
        if (!text) {
            report.push_back({ReportLine::Level::Error, mod, where.first + ": cannot be read"});
            continue;
        }
        for (Gimmick& g : ParseFile(*text, where.first, mod, where.second, report)) {
            std::string why;
            const std::string shown = g.shown;
            if (!Declare(std::move(g), &why)) report.push_back({ReportLine::Level::Error, mod, shown + ": " + why});
        }
    }
}

void Bind() {
    namespace b = ::mods::scripts::bindings;
    for (uint32_t callback = 0; callback < kCallbacks; ++callback) {
        std::vector<b::Field> fields = {b::ReadOnly("gimmick", &Object::gimmick), b::ReadOnly("stage", &Object::stage),
                                        b::ReadOnly("type", &Object::type),       b::ReadOnly("object", &Object::object),
                                        b::ReadOnly("flags", &Object::flags),     b::ReadOnly("x", &Object::x),
                                        b::ReadOnly("y", &Object::y),             b::ReadOnly("z", &Object::z),
                                        b::ReadOnly("state", &Object::state)};
        if (callback == Init) fields.push_back(b::ReadOnly("record", &Object::record));
        b::Register(callback == Init ? b::Provider(g_init, std::move(fields))
                                     : b::Provider(g_calls[callback - 1], std::move(fields)));
    }
}

std::vector<ReportLine> Check(const Resolver& resolve) {
    std::vector<ReportLine> lines;
    State& state = Live();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.checked = true;
    std::map<std::pair<std::string, uint32_t>, std::string> taken;  // (stage, type) -> gimmick
    std::set<std::string> keys;
    for (Entry& e : state.entries) {
        keys.insert(e.gimmick.key);
        e.usable.clear();
        for (const std::string& stage : e.gimmick.stages) {
            const std::optional<uint32_t> id = resolve ? resolve(stage) : std::nullopt;
            if (!id) {
                lines.push_back({ReportLine::Level::Warning, e.gimmick.mod,
                                 e.gimmick.shown + ": the gimmick " + e.gimmick.key + " names the stage '" + stage +
                                     "', which no stage registry entry is; it does not run there"});
                continue;
            }
            const auto [it, fresh] = taken.insert({{stage, e.gimmick.type}, e.gimmick.key});
            if (!fresh) {
                lines.push_back({ReportLine::Level::Warning, e.gimmick.mod,
                                 e.gimmick.shown + ": the gimmick " + e.gimmick.key + " gives type " + Hex(e.gimmick.type) +
                                     " on " + stage + ", which " + it->second + " already does; it does not run there"});
                continue;
            }
            e.usable.push_back({stage, *id});
        }
        bool any = false;
        for (uint32_t c = 0; c < kCallbacks; ++c) any = any || Provided(c, e.gimmick.key);
        if (!any) {
            lines.push_back({ReportLine::Level::Warning, e.gimmick.mod,
                             e.gimmick.shown + ": no provider of gimmick.init / exit / update / draw holds the key " +
                                 e.gimmick.key + "; nothing is registered"});
        }
    }
    for (uint32_t c = 0; c < kCallbacks; ++c) {
        for (const std::string& key : KeysOf(c)) {
            if (keys.count(key) != 0) continue;
            lines.push_back({ReportLine::Level::Warning, OwnerText(c, key),
                             std::string(kPointNames[c]) + ": the key '" + key +
                                 "' is declared by no gimmick (content/stages/<name>/gimmicks.toml or content/gimmicks/); "
                                 "the provider never runs"});
        }
    }
    return lines;
}

const std::vector<Gimmick>& Declared() {
    static std::vector<Gimmick> out;
    std::lock_guard<std::mutex> lock(Live().mutex);
    out.clear();
    for (const Entry& e : Live().entries) out.push_back(e.gimmick);
    return out;
}

std::vector<Installed> Install(const Resolver& resolve, std::vector<std::string>& problems) {
    std::vector<Installed> installed;
    State& state = Live();
    size_t count = 0;
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        count = state.entries.size();
    }
    if (count == 0) return installed;
    {
        bool checked = false;
        {
            std::lock_guard<std::mutex> lock(state.mutex);
            checked = state.checked;
        }
        if (!checked) Check(resolve);
    }
    std::vector<std::string> stages;
    for (size_t index = 0; index < count; ++index) {
        Gimmick gimmick;
        bool usable = false;
        {
            std::lock_guard<std::mutex> lock(state.mutex);
            gimmick = state.entries[index].gimmick;
            usable = !state.entries[index].usable.empty();
        }
        if (!usable) continue;
        bool any = false;
        for (uint32_t c = 0; c < kCallbacks; ++c) {
            if (!Provided(c, gimmick.key)) continue;
            const std::string name = std::string(kPointNames[c]) + " " + gimmick.key + " (type " + Hex(gimmick.type) + "; " +
                                     OwnerText(c, gimmick.key) + ")";
            const uint32_t thunk = thunks::Allocate(kOwner, name, [index, c](CpuContext* cpu) { Dispatch(index, c, cpu); });
            if (thunk == 0) {
                problems.push_back(name + ": no thunk is free; the callback keeps the type's word");
                continue;
            }
            {
                std::lock_guard<std::mutex> lock(state.mutex);
                state.entries[index].thunks[c] = thunk;
                state.taken.push_back(thunk);
            }
            installed.push_back({gimmick.key, c, thunk});
            any = true;
        }
        if (!any) continue;
        std::lock_guard<std::mutex> lock(state.mutex);
        for (const auto& [stage, id] : state.entries[index].usable) stages.push_back(stage);
    }
    stage_slots::SetLoadListener(std::move(stages), &OnLoad);
    return installed;
}

std::optional<std::pair<uint32_t, uint32_t>> FindTypeRow(const tables::GuestMemory& memory, uint32_t type) {
    for (uint32_t list = 0; list < 3; ++list) {
        const uint32_t base = ReadWord(memory, kLists[list][0]);
        const uint32_t count = ReadWord(memory, kLists[list][1]);
        if (base == 0 || count == 0 || count > kMaxRows) continue;
        for (uint32_t i = 0; i < count; ++i) {
            bool ok = false;
            const uint32_t id = ReadWord(memory, base + i * kTypeRowBytes + kTypeIdOffset, &ok);
            if (!ok) break;
            if (id == type) return std::make_pair(base + i * kTypeRowBytes, list + 1);
        }
    }
    return std::nullopt;
}

std::vector<Registered> Register(tables::GuestMemory& memory, const std::string& stage, uint32_t id) {
    std::vector<Registered> rows;
    State& state = Live();
    std::vector<ReportLine> notes;
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        for (Entry& e : state.entries) {
            const bool here = std::any_of(e.usable.begin(), e.usable.end(), [&](const auto& u) { return u.first == stage; });
            bool anyThunk = false;
            for (uint32_t c = 0; c < kCallbacks; ++c) anyThunk = anyThunk || e.thunks[c] != 0;
            if (!here || !anyThunk) continue;
            const std::optional<std::pair<uint32_t, uint32_t>> row = FindTypeRow(memory, e.gimmick.type);
            if (!row) {
                e.live = {};
                rows.push_back({e.gimmick.key, stage, e.gimmick.type, 0, 0, 0, 0, 0});
                if (state.reported.insert(e.gimmick.key + "|" + stage + "|row").second) {
                    notes.push_back({ReportLine::Level::Warning, e.gimmick.mod,
                                     "gimmick " + e.gimmick.key + " on " + stage + ": type " + Hex(e.gimmick.type) +
                                         " has no type row after the stage's Load (not in the pack's .obj_typ nor the "
                                         "built-in rows); nothing registered"});
                }
                continue;
            }
            Registration next;
            next.valid = true;
            next.stage = stage;
            next.id = id;
            next.row = row->first;
            for (uint32_t c = 0; c < kCallbacks; ++c) {
                if (e.thunks[c] == 0) continue;
                const uint32_t at = row->first + kCallbackOffset + 4 * c;
                const uint32_t word = ReadWord(memory, at);
                // A row that kept the thunk from an earlier load (second or third list) keeps the word saved then.
                next.was[c] = word == e.thunks[c] ? (e.live.row == row->first ? e.live.was[c] : 0) : word;
                WriteWord(memory, at, e.thunks[c]);
                rows.push_back({e.gimmick.key, stage, e.gimmick.type, row->first, row->second, c, e.thunks[c], next.was[c]});
                if (state.reported.insert(e.gimmick.key + "|" + stage + "|" + kCallbackNames[c]).second) {
                    notes.push_back({ReportLine::Level::Note, e.gimmick.mod,
                                     "gimmick " + e.gimmick.key + " on " + stage + ": its " + kCallbackNames[c] +
                                         " of type " + Hex(e.gimmick.type) +
                                         (next.was[c] ? " replaces the stage's " + Hex8(next.was[c]) + " (vanilla() runs it)"
                                                      : IsNewType(e.gimmick.type) ? " is added (a new type of the pack)"
                                                                                  : " is added (the type had none)")});
                }
            }
            e.live = next;
        }
    }
    for (ReportLine& line : notes) Report(std::move(line));
    return rows;
}

void SetReportSink(std::function<void(ReportLine)> sink) {
    std::lock_guard<std::mutex> lock(Live().mutex);
    Live().sink = std::move(sink);
}

Counts CountsOf(const std::string& gimmick) {
    std::lock_guard<std::mutex> lock(Live().mutex);
    for (const Entry& e : Live().entries) {
        if (e.gimmick.key == gimmick) return e.counts;
    }
    return {};
}

namespace detail {
void ResetForTests() {
    State& state = Live();
    std::vector<uint32_t> taken;
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        taken = std::move(state.taken);
        state.taken.clear();
        state.entries.clear();
        state.checked = false;
        state.reported.clear();
        state.sink = {};
    }
    for (const uint32_t thunk : taken) thunks::Release(thunk);
    stage_slots::SetLoadListener({}, {});
}
}  // namespace detail

}  // namespace mods::stage_gimmicks
