// Table schemas and table patches (runtime/include/mods/tables.h; docs/mod-system-phase2.md step 5). Schema files and
// patch files are parsed with toml11; guest RAM is reached through tables::GuestMemory.
#include "mods/tables.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <sstream>
#include <tuple>

#include <toml.hpp>

namespace mods::tables {
namespace {

namespace fs = std::filesystem;
using TomlValue = toml::ordered_value;

int TableLine(const TomlValue& value) {
    const auto& location = value.location();
    if (!location.is_ok()) return 0;
    return static_cast<int>(location.first_line_number());
}

std::string TableHex(uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%llX", static_cast<unsigned long long>(value));
    return text;
}

std::string TablePathText(const fs::path& path) {
    const std::u8string text = path.u8string();
    return std::string(text.begin(), text.end());
}

std::string TableCode(std::string text) {
    std::replace(text.begin(), text.end(), '`', '\'');
    return "`" + text + "`";
}

bool TableNameChars(std::string_view text, bool dots) {
    if (text.empty()) return false;
    for (const char c : text) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || (dots && c == '.');
        if (!ok) return false;
    }
    return true;
}

std::optional<Type> TypeFromName(std::string_view name) {
    static const std::pair<const char*, Type> kTypes[] = {{"u8", Type::U8},   {"u16", Type::U16}, {"u32", Type::U32},
                                                          {"s8", Type::S8},   {"s16", Type::S16}, {"s32", Type::S32},
                                                          {"f32", Type::F32}};
    for (const auto& [text, type] : kTypes) {
        if (name == text) return type;
    }
    return std::nullopt;
}

uint32_t LowMask(uint32_t bits) { return bits >= 32 ? 0xFFFFFFFFu : (1u << bits) - 1u; }

// The field's own range: unsigned 0 .. 2^n - 1, signed -2^(n-1) .. 2^(n-1) - 1.
void FieldRange(const Column& column, int64_t& low, int64_t& high) {
    const uint32_t bits = column.Bits();
    if (column.Signed()) {
        low = -(int64_t{1} << (bits - 1));
        high = (int64_t{1} << (bits - 1)) - 1;
    } else {
        low = 0;
        high = (int64_t{1} << bits) - 1;
    }
}

std::string NumberText(const Column& column, int64_t value) {
    if (column.hex && value >= 0) return TableHex(static_cast<uint64_t>(value));
    return std::to_string(value);
}

std::string BoundText(const Column& column, double value) {
    if (column.type == Type::F32) {
        std::ostringstream out;
        out << value;
        return out.str();
    }
    return NumberText(column, static_cast<int64_t>(value));
}

// ---- schema files ----

class SchemaParser {
public:
    SchemaParser(const std::string& file, Catalog& catalog, std::vector<std::string>& errors)
        : file_(file), catalog_(catalog), errors_(errors) {}

    void Error(int line, const std::string& text) {
        errors_.push_back(file_ + (line > 0 ? ":" + std::to_string(line) : std::string()) + ": " + text);
    }

    bool Unsigned(const TomlValue& value, const std::string& key, uint64_t max, uint64_t& out) {
        if (!value.is_integer() || value.as_integer() < 0 || static_cast<uint64_t>(value.as_integer()) > max) {
            Error(TableLine(value), key + " must be an integer from 0 to " + TableHex(max));
            return false;
        }
        out = static_cast<uint64_t>(value.as_integer());
        return true;
    }

    bool String(const TomlValue& value, const std::string& key, std::string& out) {
        if (!value.is_string() || value.as_string().empty()) {
            Error(TableLine(value), key + " must be a non-empty string");
            return false;
        }
        out = value.as_string();
        return true;
    }

    std::optional<Column> ParseColumn(const TomlValue& value, uint32_t rowSize) {
        const int line = TableLine(value);
        if (!value.is_table()) {
            Error(line, "a column must be a table such as { name = \"level\", type = \"u8\", offset = 2 }");
            return std::nullopt;
        }
        Column column;
        bool ok = true, haveName = false, haveType = false, haveOffset = false, haveShift = false;
        for (const auto& [key, field] : value.as_table()) {
            uint64_t n = 0;
            if (key == "name") {
                haveName = String(field, "name", column.name);
                if (haveName && !TableNameChars(column.name, false)) {
                    Error(TableLine(field), "column name '" + column.name + "' must be [a-z0-9_]");
                    haveName = false;
                }
                ok = ok && haveName;
            } else if (key == "type") {
                std::string text;
                if (String(field, "type", text)) {
                    if (auto type = TypeFromName(text)) {
                        column.type = *type;
                        haveType = true;
                    } else {
                        Error(TableLine(field), "type '" + text + "' is not one of u8, u16, u32, s8, s16, s32, f32");
                    }
                }
                ok = ok && haveType;
            } else if (key == "offset") {
                haveOffset = Unsigned(field, "offset", 0xFFFF, n);
                column.offset = static_cast<uint32_t>(n);
                ok = ok && haveOffset;
            } else if (key == "shift") {
                haveShift = Unsigned(field, "shift", 31, n);
                column.shift = static_cast<uint32_t>(n);
                ok = ok && haveShift;
            } else if (key == "width") {
                bool good = Unsigned(field, "width", 32, n);
                if (good && n == 0) {
                    Error(TableLine(field), "width must be 1 or more");
                    good = false;
                }
                column.width = static_cast<uint32_t>(n);
                ok = ok && good;
            } else if (key == "id") {
                ok = String(field, "id", column.ns) && ok;
            } else if (key == "range") {
                const bool pair = field.is_array() && field.as_array().size() == 2;
                bool numbers = pair;
                for (size_t i = 0; pair && i < 2; ++i) {
                    const TomlValue& bound = field.as_array()[i];
                    if (!bound.is_integer() && !bound.is_floating()) numbers = false;
                }
                if (!numbers) {
                    Error(TableLine(field), "range must be [min, max]");
                    ok = false;
                } else {
                    const auto number = [](const TomlValue& v) {
                        return v.is_integer() ? static_cast<double>(v.as_integer()) : v.as_floating();
                    };
                    column.min = number(field.as_array()[0]);
                    column.max = number(field.as_array()[1]);
                    if (*column.min > *column.max) {
                        Error(TableLine(field), "range: min is above max");
                        ok = false;
                    }
                }
            } else if (key == "hex") {
                if (!field.is_boolean()) {
                    Error(TableLine(field), "hex must be true or false");
                    ok = false;
                } else {
                    column.hex = field.as_boolean();
                }
            } else if (key == "description") {
                ok = String(field, "description", column.description) && ok;
            } else {
                Error(TableLine(field), "unknown column key '" + key + "'");
                ok = false;
            }
        }
        if (!ok) return std::nullopt;
        if (!haveName || !haveType || !haveOffset) {
            Error(line, "a column needs name, type and offset");
            return std::nullopt;
        }
        const uint32_t size = TypeSize(column.type);
        if (column.offset + size > rowSize) {
            Error(line, "column '" + column.name + "' (" + TypeName(column.type) + " at " +
                            std::to_string(column.offset) + ") does not fit in a row of " + std::to_string(rowSize) +
                            " bytes");
            return std::nullopt;
        }
        if (haveShift && column.width == 0) {
            Error(line, "column '" + column.name + "': shift needs a width");
            return std::nullopt;
        }
        if (column.width != 0) {
            if (column.type == Type::F32) {
                Error(line, "column '" + column.name + "': an f32 cannot be a bit field");
                return std::nullopt;
            }
            if (column.shift + column.width > 8 * size) {
                Error(line, "column '" + column.name + "': bits " + std::to_string(column.shift) + "-" +
                                std::to_string(column.shift + column.width - 1) + " are past its " +
                                TypeName(column.type));
                return std::nullopt;
            }
        }
        if (!column.ns.empty() && column.type == Type::F32) {
            Error(line, "column '" + column.name + "': an id column cannot be f32");
            return std::nullopt;
        }
        if (column.type != Type::F32 && column.min) {
            int64_t low = 0, high = 0;
            FieldRange(column, low, high);
            if (*column.min < static_cast<double>(low) || *column.max > static_cast<double>(high)) {
                Error(line, "column '" + column.name + "': range is outside what the field holds (" +
                                NumberText(column, low) + " to " + NumberText(column, high) + ")");
                return std::nullopt;
            }
        }
        return column;
    }

    void ParseSchema(const TomlValue& value) {
        const int line = TableLine(value);
        if (!value.is_table()) {
            Error(line, "[[schema]] must be a table");
            return;
        }
        Schema schema;
        schema.file = file_;
        schema.line = line;
        bool ok = true, haveLocation = false, haveRowSize = false, haveRows = false;
        const TomlValue* columns = nullptr;
        for (const auto& [key, field] : value.as_table()) {
            uint64_t n = 0;
            if (key == "name") {
                if (String(field, "name", schema.name) && !TableNameChars(schema.name, true)) {
                    Error(TableLine(field), "schema name '" + schema.name + "' must be [a-z0-9_.]");
                    ok = false;
                }
            } else if (key == "page") {
                ok = String(field, "page", schema.page) && ok;
            } else if (key == "description") {
                ok = String(field, "description", schema.description) && ok;
            } else if (key == "location") {
                haveLocation = ParseLocation(field, schema);
                ok = ok && haveLocation;
            } else if (key == "row_size" || key == "rows") {
                bool good = Unsigned(field, key, key == "rows" ? 0x100000 : 0xFFFF, n);
                if (good && n == 0) {
                    Error(TableLine(field), key + " must be 1 or more");
                    good = false;
                }
                (key == "rows" ? schema.rows : schema.rowSize) = static_cast<uint32_t>(n);
                (key == "rows" ? haveRows : haveRowSize) = good;
                ok = ok && good;
            } else if (key == "key") {
                ok = ParseKey(field, schema) && ok;
            } else if (key == "columns") {
                columns = &field;
            } else {
                Error(TableLine(field), "unknown schema key '" + key + "'");
                ok = false;
            }
        }
        if (schema.name.empty() || schema.page.empty() || !haveLocation || !haveRowSize || !haveRows || !columns) {
            if (ok) Error(line, "a schema needs name, page, location, row_size, rows and columns");
            return;
        }
        if (!ok) return;
        if (!columns->is_array() || columns->as_array().empty()) {
            Error(TableLine(*columns), "columns must be a non-empty array of column tables");
            return;
        }
        std::set<std::string> names;
        for (const TomlValue& item : columns->as_array()) {
            std::optional<Column> column = ParseColumn(item, schema.rowSize);
            if (!column) {
                ok = false;
                continue;
            }
            if (!names.insert(column->name).second) {
                Error(TableLine(item), "column '" + column->name + "' is there twice");
                ok = false;
                continue;
            }
            schema.columns.push_back(std::move(*column));
        }
        if (!ok) {
            Error(line, "schema '" + schema.name + "' is left out");
            return;
        }
        if (schema.inGuestRam) {
            const uint64_t end = uint64_t{schema.address} + uint64_t{schema.rowSize} * schema.rows;
            // MEM1 only, also now that mod RAM follows it at 0x81800000 (docs/mod-system-phase3.md step 1): a schema
            // names a table of the game (main.dol or what the game loads), and mod RAM holds only what the runtime
            // puts there.
            if (schema.address < 0x80000000u || end > 0x81800000u) {
                Error(line, "schema '" + schema.name + "' lies outside MEM1 (0x80000000-0x817FFFFF)");
                return;
            }
        }
        if (catalog_.schemas.count(schema.name) != 0) {
            Error(line, "schema '" + schema.name + "' is defined twice (first in " +
                            catalog_.schemas[schema.name].file + ")");
            return;
        }
        catalog_.schemas.emplace(schema.name, std::move(schema));
    }

    bool ParseLocation(const TomlValue& value, Schema& schema) {
        if (!value.is_table()) {
            Error(TableLine(value), "location must be { address = 0x... } or { pack = \"...\", entry = \"...\" }");
            return false;
        }
        bool ok = true, haveAddress = false;
        for (const auto& [key, field] : value.as_table()) {
            uint64_t n = 0;
            if (key == "address") {
                haveAddress = Unsigned(field, "address", 0xFFFFFFFFull, n);
                schema.address = static_cast<uint32_t>(n);
                ok = ok && haveAddress;
            } else if (key == "pack") {
                ok = String(field, "pack", schema.pack) && ok;
            } else if (key == "entry") {
                ok = String(field, "entry", schema.entry) && ok;
            } else {
                Error(TableLine(field), "unknown location key '" + key + "'");
                ok = false;
            }
        }
        if (!ok) return false;
        const bool pack = !schema.pack.empty() || !schema.entry.empty();
        if (haveAddress == pack || (pack && (schema.pack.empty() || schema.entry.empty()))) {
            Error(TableLine(value), "location must be { address = 0x... } or { pack = \"...\", entry = \"...\" }");
            return false;
        }
        schema.inGuestRam = haveAddress;
        return true;
    }

    bool ParseKey(const TomlValue& value, Schema& schema) {
        if (!value.is_table() || value.as_table().size() != 1) {
            Error(TableLine(value), "key must be { namespace = \"<name>\" } or { column = \"<name>\" }");
            return false;
        }
        const auto& [key, field] = *value.as_table().begin();
        if (key == "namespace") return String(field, "key namespace", schema.keyNamespace);
        if (key == "column") return String(field, "key column", schema.keyColumn);
        Error(TableLine(field), "unknown key kind '" + key + "' (namespace or column)");
        return false;
    }

    void ParseNamespace(const std::string& name, const TomlValue& value) {
        const int line = TableLine(value);
        if (!TableNameChars(name, false)) {
            Error(line, "namespace name '" + name + "' must be [a-z0-9_]");
            return;
        }
        if (!value.is_table()) {
            Error(line, "[namespace." + name + "] must be a table");
            return;
        }
        Namespace ns;
        ns.name = name;
        ns.file = file_;
        bool ok = true, haveNames = false;
        for (const auto& [key, field] : value.as_table()) {
            if (key == "page") {
                ok = String(field, "page", ns.page) && ok;
            } else if (key == "names") {
                haveNames = true;
                if (!field.is_table() || field.as_table().empty()) {
                    Error(TableLine(field), "names must be a table of name = id");
                    ok = false;
                    continue;
                }
                for (const auto& [id, number] : field.as_table()) {
                    uint64_t n = 0;
                    if (!TableNameChars(id, false)) {
                        Error(TableLine(number), "name '" + id + "' must be [a-z0-9_]");
                        ok = false;
                    } else if (Unsigned(number, id, 0x7FFFFFFF, n)) {
                        ns.names[id] = static_cast<int64_t>(n);
                    } else {
                        ok = false;
                    }
                }
            } else {
                Error(TableLine(field), "unknown namespace key '" + key + "'");
                ok = false;
            }
        }
        if (!haveNames || ns.page.empty()) {
            if (ok) Error(line, "[namespace." + name + "] needs page and names");
            return;
        }
        if (!ok) return;
        if (catalog_.namespaces.count(name) != 0) {
            Error(line, "namespace '" + name + "' is defined twice (first in " + catalog_.namespaces[name].file + ")");
            return;
        }
        catalog_.namespaces.emplace(name, std::move(ns));
    }

    void Parse(std::string_view text) {
        std::istringstream stream{std::string(text)};
        auto parsed = toml::try_parse<toml::ordered_type_config>(stream, file_);
        if (parsed.is_err()) {
            for (const toml::error_info& error : parsed.unwrap_err()) {
                int line = 0;
                if (!error.locations().empty() && error.locations().front().first.is_ok()) {
                    line = static_cast<int>(error.locations().front().first.first_line_number());
                }
                std::string message = error.title();
                if (message.rfind("[error] ", 0) == 0) message.erase(0, 8);
                Error(line, "not valid TOML: " + message);
            }
            return;
        }
        const TomlValue& root = parsed.unwrap();
        for (const auto& [key, value] : root.as_table()) {
            if (key == "schema") {
                if (!value.is_array()) {
                    Error(TableLine(value), "schema must be [[schema]] rows");
                    continue;
                }
                for (const TomlValue& item : value.as_array()) ParseSchema(item);
            } else if (key == "namespace") {
                if (!value.is_table()) {
                    Error(TableLine(value), "namespace must be [namespace.<name>] tables");
                    continue;
                }
                for (const auto& [name, item] : value.as_table()) ParseNamespace(name, item);
            } else {
                Error(TableLine(value), "unknown key '" + key + "' (a schema file holds [[schema]] and [namespace.<name>])");
            }
        }
    }

private:
    const std::string& file_;
    Catalog& catalog_;
    std::vector<std::string>& errors_;
};

// ---- patch files ----

class PatchParser {
public:
    PatchParser(const std::string& shown, const std::string& mod, const Catalog& catalog,
                std::vector<ReportLine>& report, const IdResolver* ids)
        : shown_(shown), mod_(mod), catalog_(catalog), report_(report), ids_(ids) {}

    void Error(int line, const std::string& text) {
        report_.push_back({ReportLine::Level::Error, mod_,
                           shown_ + (line > 0 ? ":" + std::to_string(line) : std::string()) + ": " + text});
    }

    void Warn(int line, const std::string& text) {
        report_.push_back({ReportLine::Level::Warning, mod_,
                           shown_ + (line > 0 ? ":" + std::to_string(line) : std::string()) + ": " + text});
    }

    // What the resolver said: the id, or a cue (into `cue`), or an error; a warning is reported and the id taken.
    std::optional<int64_t> Answer(const IdAnswer& answer, const TomlValue& value, const std::string& what,
                                  std::string* cue) {
        if (!answer.warning.empty()) Warn(TableLine(value), what + " " + answer.warning);
        if (!answer.error.empty()) {
            Error(TableLine(value), what + " " + answer.error);
            return std::nullopt;
        }
        if (!answer.cue.empty()) {
            if (cue == nullptr) {
                Error(TableLine(value), what + " '" + answer.cue + "' is a music cue, which is no key");
                return std::nullopt;
            }
            *cue = answer.cue;
            return int64_t{0};
        }
        if (!answer.id) {
            Error(TableLine(value), what + ": no id");
            return std::nullopt;
        }
        return answer.id;
    }

    // An id of `nsName` as written (tables.h "Ids"). Nothing (and an error) when it is refused; a file music cue leaves
    // its string id in `cue` (when given) and gives 0.
    std::optional<int64_t> Id(const TomlValue& value, const std::string& nsName, const std::string& what,
                              std::string* cue = nullptr) {
        const bool registry = catalog_.registries.count(nsName) != 0;
        const std::string forms = registry ? "\"vanilla:<code>\", \"<mod>:<name>\" or a number"
                                           : "\"vanilla:<name>\" or a number";
        if (value.is_integer()) {
            if (!registry) return value.as_integer();
            if (ids_ == nullptr) {
                Error(TableLine(value), what + " " + std::to_string(value.as_integer()) + ": the " + nsName +
                                            " registry is not available here");
                return std::nullopt;
            }
            return Answer(ids_->Number(nsName, value.as_integer()), value, what, nullptr);
        }
        if (!value.is_string()) {
            Error(TableLine(value), what + " must be " + forms);
            return std::nullopt;
        }
        const std::string& text = value.as_string();
        const size_t colon = text.find(':');
        if (colon == std::string::npos || colon == 0 || colon + 1 == text.size()) {
            Error(TableLine(value), what + " '" + text + "' must be " + forms);
            return std::nullopt;
        }
        if (registry) {
            if (ids_ == nullptr) {
                Error(TableLine(value), what + " '" + text + "': the " + nsName + " registry is not available here");
                return std::nullopt;
            }
            return Answer(ids_->Name(nsName, text, mod_), value, what, cue);
        }
        const std::string prefix = kVanillaIdPrefix;
        if (text.rfind(prefix, 0) != 0) {
            if (ids_ != nullptr) {
                const IdAnswer answer = ids_->Name(nsName, text, mod_);
                if (answer.Known()) return Answer(answer, value, what, cue);
            }
            Error(TableLine(value), what + " '" + text + "': the " + nsName + " namespace has the game's names (\"" +
                                        prefix + "<name>\") and numbers only; '" + text.substr(0, colon) +
                                        ":' names nothing in it");
            return std::nullopt;
        }
        const Namespace* ns = catalog_.FindNamespace(nsName);
        const std::string name = text.substr(prefix.size());
        if (ns == nullptr) {
            Error(TableLine(value), what + " '" + text + "': the namespace '" + nsName + "' has no names");
            return std::nullopt;
        }
        const auto found = ns->names.find(name);
        if (found == ns->names.end()) {
            Error(TableLine(value), what + " '" + text + "' is not a name of " + nsName + " (references: vault " +
                                        ns->page + ")");
            return std::nullopt;
        }
        return found->second;
    }

    std::optional<PatchCell> Cell(const Schema& schema, const std::string& key, const TomlValue& value) {
        PatchCell cell;
        cell.line = TableLine(value);
        const Column* column = schema.FindColumn(key);
        if (column == nullptr) {
            std::string names;
            for (const Column& c : schema.columns) names += (names.empty() ? "" : ", ") + c.name;
            Error(cell.line, schema.name + " has no column '" + key + "' (columns: " + names + "); cell skipped");
            return std::nullopt;
        }
        cell.column = column;
        const std::string what = schema.name + " " + column->name;
        if (column->type == Type::F32) {
            if (!value.is_floating() && !value.is_integer()) {
                Error(cell.line, what + " must be a number; cell skipped");
                return std::nullopt;
            }
            const double number = value.is_integer() ? static_cast<double>(value.as_integer()) : value.as_floating();
            const float single = static_cast<float>(number);
            if (!std::isfinite(number) || !std::isfinite(single) || (column->min && number < *column->min) ||
                (column->max && number > *column->max)) {
                std::string range = column->min ? " (range " + BoundText(*column, *column->min) + " to " +
                                                      BoundText(*column, *column->max) + ")"
                                                : std::string(" (a finite f32)");
                std::ostringstream text;
                text << number;
                Error(cell.line, what + " = " + text.str() + " is out of range" + range + "; cell skipped");
                return std::nullopt;
            }
            std::memcpy(&cell.bits, &single, sizeof(cell.bits));
            std::ostringstream text;
            text << number;
            cell.text = text.str();
            return cell;
        }
        int64_t number = 0;
        if (!column->ns.empty()) {
            const auto id = Id(value, column->ns, what, &cell.cue);
            if (!id) return std::nullopt;
            number = *id;
            cell.text = value.is_string() ? value.as_string() : std::string();
            // A file music cue: its stream id (and its range check) comes when its archive is composed.
            if (!cell.cue.empty()) return cell;
        } else {
            if (!value.is_integer()) {
                Error(cell.line, what + " must be an integer; cell skipped");
                return std::nullopt;
            }
            number = value.as_integer();
        }
        int64_t low = 0, high = 0;
        FieldRange(*column, low, high);
        if (column->min) low = std::max<int64_t>(low, static_cast<int64_t>(std::ceil(*column->min)));
        if (column->max) high = std::min<int64_t>(high, static_cast<int64_t>(std::floor(*column->max)));
        if (number < low || number > high) {
            const std::string shownValue = cell.text.empty() ? NumberText(*column, number)
                                                             : cell.text + " (" + NumberText(*column, number) + ")";
            Error(cell.line, what + " = " + shownValue + " is out of range " + NumberText(*column, low) + " to " +
                                 NumberText(*column, high) + "; cell skipped");
            return std::nullopt;
        }
        cell.bits = static_cast<uint32_t>(static_cast<uint64_t>(number)) & LowMask(column->Bits());
        if (cell.text.empty()) cell.text = NumberText(*column, number);
        return cell;
    }

    std::optional<PatchRow> Row(const TomlValue& value) {
        PatchRow row;
        row.line = TableLine(value);
        row.mod = mod_;
        row.file = shown_;
        if (!value.is_table()) {
            Error(row.line, "[[table]] must be a table");
            return std::nullopt;
        }
        const TomlValue* schemaValue = nullptr;
        const TomlValue* rowValue = nullptr;
        const TomlValue* keyValue = nullptr;
        const TomlValue* setValue = nullptr;
        bool ok = true;
        for (const auto& [key, field] : value.as_table()) {
            if (key == "schema") schemaValue = &field;
            else if (key == "row") rowValue = &field;
            else if (key == "key") keyValue = &field;
            else if (key == "set") setValue = &field;
            else {
                Error(TableLine(field), "unknown key '" + key + "' (a [[table]] row has schema, row or key, and set)");
                ok = false;
            }
        }
        if (!ok) {
            Error(row.line, "row skipped");
            return std::nullopt;
        }
        if (schemaValue == nullptr || !schemaValue->is_string()) {
            Error(row.line, "[[table]] needs schema = \"<name>\"; row skipped");
            return std::nullopt;
        }
        const std::string& schemaName = schemaValue->as_string();
        const Schema* schema = catalog_.FindSchema(schemaName);
        if (schema == nullptr) {
            std::string names;
            for (const auto& [name, unused] : catalog_.schemas) names += (names.empty() ? "" : ", ") + name;
            Error(TableLine(*schemaValue), "no schema '" + schemaName + "' (this runtime has " + names + "); row skipped");
            return std::nullopt;
        }
        row.schema = schema;
        if (!schema->inGuestRam) {
            Error(TableLine(*schemaValue), "schema '" + schemaName + "' is a table inside the pack entry " + schema->pack +
                                               ":" + schema->entry + "; tables in pack entries are not supported yet "
                                               "(they come with their systems in phases 7 and 8); row skipped");
            return std::nullopt;
        }
        if ((rowValue == nullptr) == (keyValue == nullptr)) {
            Error(row.line, "[[table]] needs exactly one of row and key; row skipped");
            return std::nullopt;
        }
        if (rowValue != nullptr) {
            if (!rowValue->is_integer() || rowValue->as_integer() < 0 ||
                rowValue->as_integer() >= static_cast<int64_t>(schema->rows)) {
                Error(TableLine(*rowValue), "row must be an integer from 0 to " + std::to_string(schema->rows - 1) +
                                                " (" + schema->name + " has " + std::to_string(schema->rows) +
                                                " rows); row skipped");
                return std::nullopt;
            }
            row.row = rowValue->as_integer();
        } else if (!schema->keyNamespace.empty()) {
            const auto id = Id(*keyValue, schema->keyNamespace, schema->name + " key");
            if (!id) {
                Error(TableLine(*keyValue), "row skipped");
                return std::nullopt;
            }
            row.keyText = keyValue->is_string() ? keyValue->as_string() : std::to_string(*id);
            const bool modEntry = keyValue->is_string() && row.keyText.rfind(kVanillaIdPrefix, 0) != 0;
            if (!schema->HasRow(*id)) {
                std::string why;
                if (modEntry && !schema->Relocated()) {
                    why = "an extended id; " + schema->name + " is not relocated in this runtime (no tables layout), so "
                          "it has the " + std::to_string(schema->rows) + " vanilla rows only";
                } else if (modEntry) {
                    why = "past the copy of " + schema->name + " (" + std::to_string(schema->capacity) + " rows)";
                } else {
                    why = "past the " + std::to_string(schema->rows) + " rows of " + schema->name;
                }
                Error(TableLine(*keyValue), "key " + row.keyText + " is " +
                                                (modEntry ? TableHex(static_cast<uint64_t>(*id)) : std::to_string(*id)) +
                                                ", " + why + "; row skipped");
                return std::nullopt;
            }
            row.row = *id;
        } else if (!schema->keyColumn.empty()) {
            const Column* keyColumn = schema->FindColumn(schema->keyColumn);
            if (keyColumn->ns.empty() && !keyValue->is_integer()) {
                Error(TableLine(*keyValue), schema->name + " key must be a number; row skipped");
                return std::nullopt;
            }
            const auto id = keyColumn->ns.empty() ? std::optional<int64_t>(keyValue->as_integer())
                                                  : Id(*keyValue, keyColumn->ns, schema->name + " key");
            if (!id) {
                Error(TableLine(*keyValue), "row skipped");
                return std::nullopt;
            }
            row.key = *id;
            row.keyText = keyValue->is_string() ? keyValue->as_string() : std::to_string(*id);
        } else {
            Error(TableLine(*keyValue), schema->name + " has no key; give its rows by row = <index>; row skipped");
            return std::nullopt;
        }
        if (setValue == nullptr || !setValue->is_table() || setValue->as_table().empty()) {
            Error(row.line, "[[table]] needs set = { <column> = <value>, ... }; row skipped");
            return std::nullopt;
        }
        for (const auto& [key, field] : setValue->as_table()) {
            if (auto cell = Cell(*schema, key, field)) row.cells.push_back(std::move(*cell));
        }
        if (row.cells.empty()) return std::nullopt;
        return row;
    }

    std::vector<PatchRow> Parse(std::string_view text) {
        std::vector<PatchRow> rows;
        std::istringstream stream{std::string(text)};
        auto parsed = toml::try_parse<toml::ordered_type_config>(stream, shown_);
        if (parsed.is_err()) {
            for (const toml::error_info& error : parsed.unwrap_err()) {
                int line = 0;
                if (!error.locations().empty() && error.locations().front().first.is_ok()) {
                    line = static_cast<int>(error.locations().front().first.first_line_number());
                }
                std::string message = error.title();
                if (message.rfind("[error] ", 0) == 0) message.erase(0, 8);
                Error(line, "not valid TOML: " + message + " (file skipped)");
            }
            return rows;
        }
        const TomlValue& root = parsed.unwrap();
        for (const auto& [key, value] : root.as_table()) {
            if (key != "table") {
                Error(TableLine(value), "unknown key '" + key + "' (a patch file holds [[table]] rows)");
                continue;
            }
            if (!value.is_array()) {
                Error(TableLine(value), "table must be [[table]] rows");
                continue;
            }
            for (const TomlValue& item : value.as_array()) {
                if (auto row = Row(item)) rows.push_back(std::move(*row));
            }
        }
        return rows;
    }

private:
    const std::string& shown_;
    const std::string& mod_;
    const Catalog& catalog_;
    std::vector<ReportLine>& report_;
    const IdResolver* ids_;
};

bool ReadBytes(const GuestMemory& memory, uint32_t address, uint32_t size, uint32_t& value) {
    uint8_t bytes[4] = {};
    if (!memory.Read(address, bytes, size)) return false;
    value = 0;
    for (uint32_t i = 0; i < size; ++i) value = (value << 8) | bytes[i];
    return true;
}

bool WriteBytes(GuestMemory& memory, uint32_t address, uint32_t size, uint32_t value) {
    uint8_t bytes[4] = {};
    for (uint32_t i = 0; i < size; ++i) bytes[i] = static_cast<uint8_t>(value >> (8 * (size - 1 - i)));
    return memory.Write(address, bytes, size);
}

bool RowInTable(const Schema& schema, int64_t row) { return schema.HasRow(row); }

// A value for the report: an id written as a name shows the name and its number ("`vanilla:krk` (13)"); a file music
// cue its name until its stream id is known.
std::string ValueText(const PatchCell& cell) {
    const Column& column = *cell.column;
    if (!cell.cue.empty()) return TableCode(cell.cue) + " (music cue; its stream id when its archive is composed)";
    if (!column.ns.empty() && cell.text.find(':') != std::string::npos) {
        return TableCode(cell.text) + " (" + FormatValue(column, cell.bits) + ")";
    }
    return FormatValue(column, cell.bits);
}

}  // namespace

const char* TypeName(Type type) {
    switch (type) {
    case Type::U8: return "u8";
    case Type::U16: return "u16";
    case Type::U32: return "u32";
    case Type::S8: return "s8";
    case Type::S16: return "s16";
    case Type::S32: return "s32";
    case Type::F32: return "f32";
    }
    return "?";
}

uint32_t TypeSize(Type type) {
    switch (type) {
    case Type::U8:
    case Type::S8: return 1;
    case Type::U16:
    case Type::S16: return 2;
    case Type::U32:
    case Type::S32:
    case Type::F32: return 4;
    }
    return 1;
}

const Column* Schema::FindColumn(std::string_view column) const {
    for (const Column& c : columns) {
        if (c.name == column) return &c;
    }
    return nullptr;
}

std::string Namespace::NameOf(int64_t id) const {
    for (const auto& [name, value] : names) {
        if (value == id) return name;
    }
    return {};
}

const Schema* Catalog::FindSchema(std::string_view name) const {
    const auto found = schemas.find(std::string(name));
    return found == schemas.end() ? nullptr : &found->second;
}

const Namespace* Catalog::FindNamespace(std::string_view name) const {
    const auto found = namespaces.find(std::string(name));
    return found == namespaces.end() ? nullptr : &found->second;
}

void ParseSchemaFile(std::string_view text, const std::string& file, Catalog& catalog,
                     std::vector<std::string>& errors) {
    SchemaParser parser(file, catalog, errors);
    parser.Parse(text);
}

void CheckCatalog(Catalog& catalog, std::vector<std::string>& errors) {
    // Phase 4 step 7: a registry's ids come from the registry (mods/registry.h); a schema file cannot name them again.
    for (auto it = catalog.namespaces.begin(); it != catalog.namespaces.end();) {
        if (catalog.registries.count(it->first) == 0) {
            ++it;
            continue;
        }
        errors.push_back(it->second.file + ": namespace '" + it->first + "' is a registry (mods/registry.h), whose "
                         "entries name its ids; the schema file's names are left out");
        it = catalog.namespaces.erase(it);
    }
    for (auto it = catalog.schemas.begin(); it != catalog.schemas.end();) {
        const Schema& schema = it->second;
        const std::string where = schema.file + ":" + std::to_string(schema.line) + ": schema '" + schema.name + "' ";
        bool ok = true;
        const auto known = [&](const std::string& ns) {
            return catalog.namespaces.count(ns) != 0 || catalog.registries.count(ns) != 0;
        };
        if (!schema.keyNamespace.empty() && !known(schema.keyNamespace)) {
            errors.push_back(where + "has key namespace '" + schema.keyNamespace +
                             "', which no schema file defines and no registry is");
            ok = false;
        }
        if (!schema.keyColumn.empty()) {
            const Column* column = schema.FindColumn(schema.keyColumn);
            if (column == nullptr) {
                errors.push_back(where + "has key column '" + schema.keyColumn + "', which it does not have");
                ok = false;
            } else if (column->type == Type::F32) {
                errors.push_back(where + "has an f32 key column");
                ok = false;
            }
        }
        for (const Column& column : schema.columns) {
            if (!column.ns.empty() && !known(column.ns)) {
                errors.push_back(where + "column '" + column.name + "' has id namespace '" + column.ns +
                                 "', which no schema file defines and no registry is");
                ok = false;
            }
        }
        if (ok) {
            ++it;
        } else {
            errors.push_back(where + "is left out");
            it = catalog.schemas.erase(it);
        }
    }
}

Catalog LoadCatalog(const std::vector<EmbeddedFile>& files, std::vector<std::string>& errors,
                    const std::set<std::string>& registries) {
    Catalog catalog;
    catalog.registries = registries;
    for (const EmbeddedFile& file : files) {
        ParseSchemaFile(std::string_view(reinterpret_cast<const char*>(file.data), file.size), file.name, catalog,
                        errors);
    }
    CheckCatalog(catalog, errors);
    return catalog;
}

const Catalog& EmbeddedCatalog(std::vector<std::string>* errors) {
    static std::vector<std::string> loadErrors;
    static const Catalog catalog =
        LoadCatalog(EmbeddedSchemaFiles(), loadErrors,
                    std::set<std::string>(std::begin(mods::kRegistryNamespaces), std::end(mods::kRegistryNamespaces)));
    if (errors != nullptr) *errors = loadErrors;
    return catalog;
}

std::vector<PatchRow> ParsePatchFile(std::string_view text, const std::string& shown, const std::string& mod,
                                     const Catalog& catalog, std::vector<ReportLine>& report,
                                     const IdResolver* ids) {
    PatchParser parser(shown, mod, catalog, report, ids);
    return parser.Parse(text);
}

std::vector<PatchRow> CollectPatches(const fs::path& patchesDirectory, const std::string& mod, const Catalog& catalog,
                                     std::vector<ReportLine>& report, const IdResolver* ids) {
    std::vector<PatchRow> rows;
    std::error_code ec;
    if (!fs::is_directory(patchesDirectory, ec)) return rows;
    std::vector<std::pair<std::string, fs::path>> files;
    for (fs::directory_iterator it(patchesDirectory, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec)) {
        const std::string name = TablePathText(it->path().filename());
        std::error_code entryError;
        if (it->is_directory(entryError)) {
            report.push_back({ReportLine::Level::Warning, mod,
                              std::string(kModPatchesFolder) + "/" + name + "/: patches/ holds *.patch.toml files only; "
                                                                           "the folder is ignored"});
            continue;
        }
        const std::string suffix = kPatchFileSuffix;
        if (name.size() <= suffix.size() || name.compare(name.size() - suffix.size(), suffix.size(), suffix) != 0) {
            report.push_back({ReportLine::Level::Warning, mod,
                              std::string(kModPatchesFolder) + "/" + name + " is not a *" + suffix + " file (ignored)"});
            continue;
        }
        files.emplace_back(name, it->path());
    }
    if (ec) {
        report.push_back({ReportLine::Level::Error, mod, "cannot list " + TablePathText(patchesDirectory) + ": " +
                                                             ec.message()});
    }
    std::sort(files.begin(), files.end());
    for (const auto& [name, path] : files) {
        const std::string shown = std::string(kModPatchesFolder) + "/" + name;
        std::ifstream stream(path, std::ios::binary);
        std::ostringstream text;
        text << stream.rdbuf();
        if (!stream && !stream.eof()) {
            report.push_back({ReportLine::Level::Error, mod, shown + ": cannot be read"});
            continue;
        }
        std::vector<PatchRow> fileRows = ParsePatchFile(text.str(), shown, mod, catalog, report, ids);
        for (PatchRow& row : fileRows) rows.push_back(std::move(row));
    }
    return rows;
}

bool BufferMemory::Read(uint32_t address, uint8_t* out, size_t size) const {
    if (address < base_ || uint64_t{address} - base_ + size > bytes_.size()) return false;
    std::memcpy(out, bytes_.data() + (address - base_), size);
    return true;
}

bool BufferMemory::Write(uint32_t address, const uint8_t* in, size_t size) {
    if (address < base_ || uint64_t{address} - base_ + size > bytes_.size()) return false;
    std::memcpy(bytes_.data() + (address - base_), in, size);
    return true;
}

std::optional<uint32_t> ReadField(const Schema& schema, int64_t row, const Column& column, const GuestMemory& memory) {
    if (!schema.inGuestRam || !RowInTable(schema, row)) return std::nullopt;
    uint32_t value = 0;
    if (!ReadBytes(memory, schema.RowAddress(row) + column.offset, TypeSize(column.type), value)) return std::nullopt;
    if (column.width != 0) value = (value >> column.shift) & LowMask(column.width);
    return value;
}

bool WriteField(const Schema& schema, int64_t row, const Column& column, uint32_t bits, GuestMemory& memory) {
    if (!schema.inGuestRam || !RowInTable(schema, row)) return false;
    const uint32_t address = schema.RowAddress(row) + column.offset;
    const uint32_t size = TypeSize(column.type);
    uint32_t value = bits & LowMask(column.Bits());
    if (column.width != 0) {
        uint32_t container = 0;
        if (!ReadBytes(memory, address, size, container)) return false;
        const uint32_t mask = LowMask(column.width) << column.shift;
        value = (container & ~mask) | ((value << column.shift) & mask);
    }
    return WriteBytes(memory, address, size, value);
}

std::string FormatValue(const Column& column, uint32_t bits) {
    bits &= LowMask(column.Bits());
    if (column.type == Type::F32) {
        float value = 0.0f;
        std::memcpy(&value, &bits, sizeof(value));
        std::ostringstream text;
        text << value;
        return text.str();
    }
    int64_t value = bits;
    const uint32_t width = column.Bits();
    if (column.Signed() && width < 64 && (bits >> (width - 1)) & 1u) value -= int64_t{1} << width;
    return NumberText(column, value);
}

std::string RowText(const PatchRow& row) {
    if (row.keyText.empty()) return std::to_string(row.row);
    if (row.row < 0) return "key " + TableCode(row.keyText);
    if (row.keyText.find(':') != std::string::npos) return std::to_string(row.row) + " (" + TableCode(row.keyText) + ")";
    return std::to_string(row.row);
}

MergeResult Merge(const std::vector<PatchRow>& rows, const GuestMemory* memory) {
    MergeResult result;
    // A cell: schema, the row (or "key <n>" while a key-column row is not resolved), the column -> its values so far.
    std::map<std::tuple<std::string, std::string, std::string>, std::vector<size_t>> history;
    std::map<std::tuple<std::string, std::string, std::string>, size_t> cellIndex;
    for (const PatchRow& source : rows) {
        PatchRow row = source;
        if (row.row < 0 && memory != nullptr) {
            // A key-column row: the first row whose key column holds the key.
            const Column* keyColumn = row.schema->FindColumn(row.schema->keyColumn);
            for (int64_t r = 0; keyColumn != nullptr && r < static_cast<int64_t>(row.schema->rows); ++r) {
                const auto value = ReadField(*row.schema, r, *keyColumn, *memory);
                if (value && *value == (static_cast<uint32_t>(row.key) & LowMask(keyColumn->Bits()))) {
                    row.row = r;
                    break;
                }
            }
            if (row.row < 0) {
                result.report.push_back({ReportLine::Level::Error, row.mod,
                                         row.file + ":" + std::to_string(row.line) + ": no row of " + row.schema->name +
                                             " has " + row.schema->keyColumn + " = " + row.keyText + "; row skipped"});
                continue;
            }
        }
        const std::string rowKey = row.row >= 0 ? std::to_string(row.row) : "key " + std::to_string(row.key);
        for (const PatchCell& cell : row.cells) {
            TablePatch patch;
            patch.schema = row.schema->name;
            patch.row = RowText(row);
            patch.column = cell.column->name;
            patch.value = ValueText(cell);
            patch.mod = row.mod;
            const auto id = std::make_tuple(row.schema->name, rowKey, cell.column->name);
            std::vector<size_t>& earlier = history[id];
            patch.over = earlier.empty() ? std::string("vanilla") : result.patches[earlier.back()].mod;
            earlier.push_back(result.patches.size());
            result.patches.push_back(std::move(patch));
            if (row.row < 0) continue;
            const auto found = cellIndex.find(id);
            if (found == cellIndex.end()) {
                cellIndex[id] = result.cells.size();
                result.cells.push_back({row.schema, row.row, cell.column, cell.bits, cell.cue, row.mod, earlier});
            } else {
                Cell& existing = result.cells[found->second];
                existing.bits = cell.bits;
                existing.cue = cell.cue;
                existing.mod = row.mod;
                existing.patches = earlier;
            }
        }
    }
    return result;
}

ApplyResult Apply(const std::vector<Cell>& cells, GuestMemory& memory, std::vector<TablePatch>& patches) {
    ApplyResult result;
    std::vector<bool> written(cells.size(), false);
    for (size_t i = 0; i < cells.size(); ++i) {
        const Cell& cell = cells[i];
        const auto before = ReadField(*cell.schema, cell.row, *cell.column, memory);
        if (!before || !WriteField(*cell.schema, cell.row, *cell.column, cell.bits, memory)) {
            result.report.push_back({ReportLine::Level::Error, cell.mod,
                                     "table " + cell.schema->name + " row " + std::to_string(cell.row) + " " +
                                         cell.column->name + ": " + TableHex(cell.schema->RowAddress(cell.row) +
                                                                             cell.column->offset) +
                                         " is not in guest RAM; not written"});
            continue;
        }
        written[i] = true;
        ++result.written;
        // The cell's first value replaces the game's value; the last one is what the game reads.
        for (const size_t patch : cell.patches) {
            if (patch < patches.size()) patches[patch].was = FormatValue(*cell.column, *before);
        }
        if (!cell.patches.empty() && cell.patches.back() < patches.size()) patches[cell.patches.back()].applied = true;
    }
    // Read back after every write, so fields that share a byte show their final state.
    for (size_t i = 0; i < cells.size(); ++i) {
        if (!written[i]) continue;
        const Cell& cell = cells[i];
        const auto after = ReadField(*cell.schema, cell.row, *cell.column, memory);
        const std::string where = "table " + cell.schema->name + " row " + std::to_string(cell.row) + " " +
                                  cell.column->name;
        if (!after || *after != (cell.bits & LowMask(cell.column->Bits()))) {
            result.report.push_back({ReportLine::Level::Error, cell.mod,
                                     where + ": reads back " + (after ? FormatValue(*cell.column, *after) : "nothing") +
                                         " after writing " + FormatValue(*cell.column, cell.bits)});
            continue;
        }
        result.log.push_back("[mods] " + where + " = " + FormatValue(*cell.column, *after) + " (" + cell.mod + ")");
    }
    return result;
}

}  // namespace mods::tables
