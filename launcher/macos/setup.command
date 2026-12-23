#!/usr/bin/env bash
# Entry point bundled in "One Piece Grand Recompilation Setup.app". The package contains
# source and tools only; a user's own verified GameCube disc is extracted into Application Support.
set -euo pipefail

resources=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
workspace_source="$resources/workspace"
cmake_bin="$resources/tools/cmake/bin/cmake"
app_name="One Piece Grand Recompilation"
# The runtime's own per-user directory (kApplicationDirectoryName): Config.toml, Logs, Cache and the memory card
# (aurora's GCI folder "USA/Card A", one .gci file per save) live here.
support_root="$HOME/Library/Application Support/$app_name"
workspace="$support_root/BuildWorkspace"
products="$support_root/Products"

fail() { printf 'One Piece: Grand Recompilation Setup: %s\n' "$*" >&2; exit 1; }
notice() {
    /usr/bin/osascript - "$1" >/dev/null <<'APPLESCRIPT'
on run argv
    display dialog (item 1 of argv) buttons {"OK"} default button "OK" with icon caution
end run
APPLESCRIPT
}
usage() {
    cat <<'EOF'
Usage: setup.command --game IMAGE [--install-location {user|applications}]

Without arguments this script opens a file picker for the disc image. It is normally launched by
"One Piece Grand Recompilation Setup.app", not run directly.
EOF
}

game=""; install_location=applications
while (($#)); do
    case "$1" in
        --game) game=${2:-}; shift 2 ;;
        --install-location) install_location=${2:-}; shift 2 ;;
        -h|--help) usage; exit 0 ;;
        *) fail "unknown option: $1" ;;
    esac
done
[[ "$install_location" == user || "$install_location" == applications ]] || fail '--install-location must be user or applications'

host_arch=$(uname -m)
case "$host_arch" in arm64|x86_64) ;; *) fail "unsupported macOS architecture: $host_arch" ;; esac
# Same x86-64-v2 check as runtime/src/host_cpu_baseline.cpp, before anything is built;
# local-build-macos.command builds for v2 when the CPU lacks v3.
if [[ "$host_arch" == x86_64 ]]; then
    cpu_features=$(/usr/sbin/sysctl -n machdep.cpu.features machdep.cpu.extfeatures 2>/dev/null | tr '\n' ' ' || true)
    if [[ -n "${cpu_features// /}" ]]; then
        missing_features=""
        for feature in SSE3=SSE3 SSSE3=SSSE3 CX16=CMPXCHG16B SSE4.1=SSE4.1 SSE4.2=SSE4.2 POPCNT=POPCNT \
                LAHF=LAHF-SAHF; do
            [[ " $cpu_features " == *" ${feature%%=*} "* ]] || missing_features+="${missing_features:+, }${feature#*=}"
        done
        if [[ -n "$missing_features" ]]; then
            message="This build needs a processor that supports the x86-64-v2 instruction set.

Missing on this machine: $missing_features

x86-64-v2 covers Intel Core processors from Nehalem (2008) onward and AMD processors from Jaguar (2013) onward."
            printf 'One Piece: Grand Recompilation Setup: %s\n' "$message" >&2
            notice "$message"
            exit 1
        fi
    fi
fi
host_tools="$resources/tools/$host_arch"
translator="$host_tools/Translator.Cli"
setup_cli="$host_tools/opga-recomp-setup"
ninja_bin="$host_tools/ninja"

if [[ -z "$game" ]]; then
    game=$(/usr/bin/osascript <<'APPLESCRIPT'
set selectedFile to choose file with prompt "Choose your own One Piece Grand Adventure GameCube disc image (NTSC-U, GOQEAF; ISO, GCM, RVZ, WIA, GCZ or CISO)"
POSIX path of selectedFile
APPLESCRIPT
) || exit 0
fi

[[ -x "$translator" ]] || fail 'the packaged Translator.Cli is missing or not executable'
[[ -x "$setup_cli" ]] || fail 'the packaged opga-recomp-setup is missing or not executable'
[[ -x "$cmake_bin" && -x "$ninja_bin" ]] || fail 'the packaged CMake or Ninja tool is missing'
if ! /usr/bin/xcode-select -p >/dev/null 2>&1; then
    notice 'Xcode Command Line Tools are required once to compile the game. Click OK, complete the Apple installer, then run the setup again.'
    /usr/bin/xcode-select --install || true
    exit 1
fi
for tool in "$translator" "$setup_cli" "$cmake_bin" "$ninja_bin"; do
    /usr/bin/lipo "$tool" -verify_arch "$host_arch" >/dev/null 2>&1 || \
        fail "the packaged $(basename "$tool") does not support $host_arch"
done

mkdir -p "$support_root" "$products"

"$resources/sync-workspace.command" "$workspace_source" "$workspace"

# shellcheck source=../build-cache.sh
source "$workspace/launcher/build-cache.sh"
"$workspace/launcher/macos/extract-disc.command" --workspace "$workspace" --game "$game" \
    --assets-dir "$workspace/Assets" --setup-cli "$setup_cli"
opga_resolve_project "$workspace" "$workspace/Assets" >/dev/null || fail 'the extracted game cannot be built'

icon_dir="$workspace/build/icon"
"$setup_cli" make-icon --data-root "$workspace/Assets/DATA" --out "$icon_dir" >/dev/null ||
    fail 'the game icon could not be created from the disc banner (files/opening.bnr)'

"$workspace/launcher/local-build-macos.command" --workspace "$workspace" --output-dir "$products" \
    --icon-dir "$icon_dir" --cmake "$cmake_bin" --ninja "$ninja_bin" --translator-bin "$translator"

config="$support_root/Config.toml"
toml_string() { printf '%s' "$1" | sed -e 's/\\/\\\\/g' -e 's/"/\\"/g'; }
set_path() {
    local key=$1 value=$2 encoded line temporary
    encoded=$(toml_string "$value"); line="$key = \"$encoded\""; temporary="$config.tmp"
    touch "$config"
    if grep -q '^[[:space:]]*\[paths\][[:space:]]*$' "$config"; then
        awk -v key="$key" -v line="$line" '
            /^[[:space:]]*\[paths\][[:space:]]*$/ { print; print line; inside = 1; next }
            inside && /^[[:space:]]*\[/ { inside = 0 }
            inside && $0 ~ "^[[:space:]]*" key "[[:space:]]*=" { next }
            { print }
        ' "$config" > "$temporary"
    else
        { cat "$config"; printf '\n[paths]\n%s\n' "$line"; } > "$temporary"
    fi
    mv "$temporary" "$config"
}
set_path dvd_root "$workspace/Assets/DATA"
# The keyboard / mouse button prompts and the Cheats pause-menu item, as RuntimeConfiguration.EnsureFeatureDefaults
# does on Windows and Linux: a key the file already has (a player's own choice) is kept.
ensure_default() {
    local section=$1 key=$2 value=$3 temporary="$config.tmp"
    if awk -v section="$section" -v key="$key" '
        /^[[:space:]]*\[/ { inside = ($0 ~ "^[[:space:]]*\\[" section "\\][[:space:]]*$") }
        inside && $0 ~ "^[[:space:]]*" key "[[:space:]]*=" { found = 1 }
        END { exit found ? 0 : 1 }' "$config"; then
        return
    fi
    if grep -q "^[[:space:]]*\[$section\][[:space:]]*$" "$config"; then
        awk -v section="$section" -v line="$key = $value" '
            { print }
            $0 ~ "^[[:space:]]*\\[" section "\\][[:space:]]*$" { print line }
        ' "$config" > "$temporary"
    else
        { cat "$config"; printf '\n[%s]\n%s = %s\n' "$section" "$key" "$value"; } > "$temporary"
    fi
    mv "$temporary" "$config"
}
ensure_default video keyboard_prompts true
ensure_default game cheats_menu true

destination="$HOME/Applications"
if [[ "$install_location" == applications ]]; then destination=/Applications; fi
app="$app_name.app"
[[ -d "$products/$app" ]] || fail "the build did not produce $products/$app"
if [[ "$destination" == /Applications ]]; then
    /usr/bin/osascript - "$products/$app" "/Applications/$app" <<'APPLESCRIPT'
on run argv
    set sourcePath to quoted form of (item 1 of argv)
    set installedPath to quoted form of (item 2 of argv)
    do shell script "mkdir -p /Applications && rm -rf " & installedPath & " && /usr/bin/ditto " & sourcePath & " " & installedPath with administrator privileges
end run
APPLESCRIPT
else
    mkdir -p "$destination"; rm -rf "${destination:?}/$app"; /usr/bin/ditto "$products/$app" "$destination/$app"
fi
notice "Installation complete. \"$app_name\" is in $destination."
