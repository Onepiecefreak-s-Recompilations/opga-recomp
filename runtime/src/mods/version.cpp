// Mod versions and version requirements (runtime/include/mods/version.h, docs/mod-system-phase1.md step 1).
#include "mods/version.h"

#include <tuple>

namespace mods {
namespace {

bool VersionIsDigit(char c) { return c >= '0' && c <= '9'; }

bool VersionIsIdentChar(char c) {
    return VersionIsDigit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-';
}

bool VersionAllDigits(std::string_view text) {
    if (text.empty()) return false;
    for (const char c : text) {
        if (!VersionIsDigit(c)) return false;
    }
    return true;
}

bool VersionFail(std::string* error, std::string message) {
    if (error != nullptr) *error = std::move(message);
    return false;
}

// A MAJOR / MINOR / PATCH number: digits, no leading zero, fits in 64 bits.
bool VersionNumber(std::string_view text, uint64_t& out, std::string* error, std::string_view whole) {
    if (!VersionAllDigits(text)) {
        return VersionFail(error, "'" + std::string(whole) + "' is not a version (MAJOR.MINOR.PATCH)");
    }
    if (text.size() > 1 && text[0] == '0') {
        return VersionFail(error, "'" + std::string(whole) + "': a version number has no leading zero");
    }
    uint64_t value = 0;
    for (const char c : text) {
        const uint64_t digit = static_cast<uint64_t>(c - '0');
        if (value > (UINT64_MAX - digit) / 10) {
            return VersionFail(error, "'" + std::string(whole) + "': a version number is too large");
        }
        value = value * 10 + digit;
    }
    out = value;
    return true;
}

// Dot-separated identifiers of a prerelease or build part.
bool VersionIdentifiers(std::string_view text, bool prerelease, std::vector<std::string>& out, std::string* error,
                        std::string_view whole) {
    out.clear();
    size_t start = 0;
    while (true) {
        const size_t dot = text.find('.', start);
        const std::string_view ident = text.substr(start, dot == std::string_view::npos ? std::string_view::npos
                                                                                         : dot - start);
        if (ident.empty()) {
            return VersionFail(error, "'" + std::string(whole) + "': an empty " +
                                          (prerelease ? "prerelease" : "build") + " identifier");
        }
        for (const char c : ident) {
            if (!VersionIsIdentChar(c)) {
                return VersionFail(error, "'" + std::string(whole) + "': a " +
                                              (prerelease ? "prerelease" : "build") +
                                              " identifier is [0-9A-Za-z-]");
            }
        }
        if (prerelease && ident.size() > 1 && ident[0] == '0' && VersionAllDigits(ident)) {
            return VersionFail(error,
                               "'" + std::string(whole) + "': a numeric prerelease identifier has no leading zero");
        }
        out.emplace_back(ident);
        if (dot == std::string_view::npos) break;
        start = dot + 1;
    }
    return true;
}

std::string_view VersionTrim(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
    return text;
}

int ComparePrereleaseIdent(const std::string& a, const std::string& b) {
    const bool aNum = VersionAllDigits(a);
    const bool bNum = VersionAllDigits(b);
    if (aNum && bNum) {
        if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;  // no leading zeros: longer is larger
        return a.compare(b) < 0 ? -1 : (a.compare(b) > 0 ? 1 : 0);
    }
    if (aNum != bNum) return aNum ? -1 : 1;  // numeric identifiers are lower than alphanumeric ones
    const int c = a.compare(b);
    return c < 0 ? -1 : (c > 0 ? 1 : 0);
}

int CompareNumbers(const Version& a, const Version& b) {
    const auto ta = std::tie(a.major, a.minor, a.patch);
    const auto tb = std::tie(b.major, b.minor, b.patch);
    return ta < tb ? -1 : (tb < ta ? 1 : 0);
}

// The exclusive upper bound of ^ and ~ (numbers only).
Version UpperBound(const VersionTerm& term) {
    const Version& v = term.version;
    Version upper;
    if (term.op == VersionTerm::Op::Tilde) {
        if (v.parts == 1) {
            upper.major = v.major + 1;
        } else {
            upper.major = v.major;
            upper.minor = v.minor + 1;
        }
        return upper;
    }
    // Caret: bump the left-most non-zero part among those given; all given parts zero bumps the last given one.
    if (v.major != 0 || v.parts == 1) {
        upper.major = v.major + 1;
    } else if (v.minor != 0 || v.parts == 2) {
        upper.minor = v.minor + 1;
    } else {
        upper.minor = v.minor;
        upper.patch = v.patch + 1;
    }
    return upper;
}

bool TermHolds(const VersionTerm& term, const Version& version) {
    switch (term.op) {
    case VersionTerm::Op::Any: return true;
    case VersionTerm::Op::Equal: return CompareVersions(version, term.version) == 0;
    case VersionTerm::Op::Greater: return CompareVersions(version, term.version) > 0;
    case VersionTerm::Op::GreaterEqual: return CompareVersions(version, term.version) >= 0;
    case VersionTerm::Op::Less: return CompareVersions(version, term.version) < 0;
    case VersionTerm::Op::LessEqual: return CompareVersions(version, term.version) <= 0;
    case VersionTerm::Op::Caret:
    case VersionTerm::Op::Tilde:
        return CompareVersions(version, term.version) >= 0 && CompareNumbers(version, UpperBound(term)) < 0;
    }
    return false;
}

}  // namespace

std::optional<Version> ParseVersion(std::string_view text, std::string* error) {
    const std::string_view whole = text;
    if (text.empty()) {
        VersionFail(error, "an empty version");
        return std::nullopt;
    }
    Version version;
    std::string_view core = text;
    std::string_view pre;
    std::string_view build;
    const size_t plus = core.find('+');
    if (plus != std::string_view::npos) {
        build = core.substr(plus + 1);
        core = core.substr(0, plus);
        std::vector<std::string> idents;
        if (!VersionIdentifiers(build, false, idents, error, whole)) return std::nullopt;
        version.build = std::string(build);
    }
    const size_t dash = core.find('-');
    if (dash != std::string_view::npos) {
        pre = core.substr(dash + 1);
        core = core.substr(0, dash);
        if (!VersionIdentifiers(pre, true, version.prerelease, error, whole)) return std::nullopt;
    }
    uint64_t* parts[3] = {&version.major, &version.minor, &version.patch};
    int count = 0;
    size_t start = 0;
    while (true) {
        if (count == 3) {
            VersionFail(error, "'" + std::string(whole) + "' has more than three version numbers");
            return std::nullopt;
        }
        const size_t dot = core.find('.', start);
        const std::string_view number =
            core.substr(start, dot == std::string_view::npos ? std::string_view::npos : dot - start);
        if (!VersionNumber(number, *parts[count], error, whole)) return std::nullopt;
        ++count;
        if (dot == std::string_view::npos) break;
        start = dot + 1;
    }
    version.parts = count;
    return version;
}

int CompareVersions(const Version& a, const Version& b) {
    if (const int numbers = CompareNumbers(a, b); numbers != 0) return numbers;
    if (a.prerelease.empty() || b.prerelease.empty()) {
        if (a.prerelease.empty() == b.prerelease.empty()) return 0;
        return a.prerelease.empty() ? 1 : -1;  // a release is higher than its prereleases
    }
    const size_t n = a.prerelease.size() < b.prerelease.size() ? a.prerelease.size() : b.prerelease.size();
    for (size_t i = 0; i < n; ++i) {
        if (const int c = ComparePrereleaseIdent(a.prerelease[i], b.prerelease[i]); c != 0) return c;
    }
    if (a.prerelease.size() == b.prerelease.size()) return 0;
    return a.prerelease.size() < b.prerelease.size() ? -1 : 1;
}

std::string FormatVersion(const Version& version) {
    std::string text = std::to_string(version.major) + "." + std::to_string(version.minor) + "." +
                       std::to_string(version.patch);
    for (size_t i = 0; i < version.prerelease.size(); ++i) text += (i == 0 ? "-" : ".") + version.prerelease[i];
    return text;
}

bool Requirement::Satisfies(const Version& version) const {
    for (const VersionTerm& term : terms) {
        if (!TermHolds(term, version)) return false;
    }
    return true;
}

std::optional<Requirement> ParseRequirement(std::string_view text, std::string* error) {
    Requirement requirement;
    requirement.text = std::string(text);
    if (VersionTrim(text).empty()) {
        VersionFail(error, "an empty version requirement");
        return std::nullopt;
    }
    size_t start = 0;
    while (true) {
        const size_t comma = text.find(',', start);
        std::string_view term =
            VersionTrim(text.substr(start, comma == std::string_view::npos ? std::string_view::npos : comma - start));
        if (term.empty()) {
            VersionFail(error, "'" + std::string(text) + "' has an empty term");
            return std::nullopt;
        }
        VersionTerm parsed;
        if (term == "*") {
            parsed.op = VersionTerm::Op::Any;
        } else {
            struct OpText {
                std::string_view text;
                VersionTerm::Op op;
            };
            static constexpr OpText kOps[] = {
                {">=", VersionTerm::Op::GreaterEqual}, {"<=", VersionTerm::Op::LessEqual},
                {">", VersionTerm::Op::Greater},       {"<", VersionTerm::Op::Less},
                {"=", VersionTerm::Op::Equal},         {"^", VersionTerm::Op::Caret},
                {"~", VersionTerm::Op::Tilde},
            };
            parsed.op = VersionTerm::Op::Equal;  // a bare version
            for (const OpText& op : kOps) {
                if (term.substr(0, op.text.size()) == op.text) {
                    parsed.op = op.op;
                    term = VersionTrim(term.substr(op.text.size()));
                    break;
                }
            }
            std::string versionError;
            const std::optional<Version> version = ParseVersion(term, &versionError);
            if (!version) {
                VersionFail(error, "'" + std::string(text) + "': " + versionError);
                return std::nullopt;
            }
            parsed.version = *version;
        }
        requirement.terms.push_back(std::move(parsed));
        if (comma == std::string_view::npos) break;
        start = comma + 1;
    }
    return requirement;
}

}  // namespace mods
