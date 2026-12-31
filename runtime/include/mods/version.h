#pragma once

// Mod versions and version requirements (docs/mod-system-design.md 5.3 `version = "1.2.0"` and
// `[dependencies] "core-ui-kit" = ">=0.3"`; mod system phase 1 step 1 in docs/mod-system-phase1.md).
//
// A version is semver: MAJOR.MINOR.PATCH with an optional -prerelease and an optional +build. MINOR and PATCH may be
// left out ("1.2", "1"); a missing part is 0. Numbers have no leading zeros. Two versions compare by their numbers,
// then by the prerelease as semver 2.0.0 section 11 orders it (a version with a prerelease is lower than the same
// version without one); the build part is ignored.
//
// A requirement is a comma-separated AND of terms:
//   *          any version
//   =1.2.3     exactly 1.2.3 (a bare "1.2.3" means the same; "=1.2" is 1.2.0)
//   >1.2  >=1.2  <2  <=2.1.0
//   ^1.2.3     >=1.2.3 and below the next left-most non-zero part: <2.0.0; ^0.2.3 is <0.3.0, ^0.0.3 is <0.0.4,
//              ^1.2 is <2.0.0, ^0.0 is <0.1.0, ^0 is <1.0.0
//   ~1.2.3     >=1.2.3 <1.3.0; ~1.2 is <1.3.0, ~1 is <2.0.0
// The upper bound of ^ and ~ compares the numbers only, so ^1.2.3 refuses 2.0.0-beta as well as 2.0.0.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mods {

struct Version {
    uint64_t major = 0;
    uint64_t minor = 0;
    uint64_t patch = 0;
    std::vector<std::string> prerelease;  // the dot-separated identifiers after '-', empty for a release
    std::string build;                    // after '+', ignored when comparing
    int parts = 3;                        // how many of MAJOR.MINOR.PATCH the text gave (1-3): ^ and ~ use it
};

// Parses a version; std::nullopt (and *error) when the text is not one.
std::optional<Version> ParseVersion(std::string_view text, std::string* error = nullptr);

// <0, 0 or >0 as a is lower than, equal to or higher than b (semver precedence; the build part is ignored).
int CompareVersions(const Version& a, const Version& b);

// "1.2.0", "1.2.0-beta.1" (always three numbers; no build part).
std::string FormatVersion(const Version& version);

struct VersionTerm {
    enum class Op { Any, Equal, Greater, GreaterEqual, Less, LessEqual, Caret, Tilde };
    Op op = Op::Any;
    Version version;
};

struct Requirement {
    std::vector<VersionTerm> terms;  // all must hold
    std::string text;                // as written

    bool Satisfies(const Version& version) const;
};

// Parses a requirement; std::nullopt (and *error) when a term is not one.
std::optional<Requirement> ParseRequirement(std::string_view text, std::string* error = nullptr);

}  // namespace mods
