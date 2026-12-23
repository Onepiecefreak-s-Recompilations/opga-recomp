#!/usr/bin/env bash
# Extract a user-owned One Piece Grand Adventure GameCube disc image (NTSC-U, GOQEAF) for a local build.
# This script deliberately contains no game data and is intended for the macOS setup application and
# for maintainers testing that setup path.
set -euo pipefail

script_dir=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
# shellcheck source=../build-cache.sh
source "$script_dir/../build-cache.sh"

fail() { printf 'extract-disc.command: error: %s\n' "$*" >&2; exit 1; }
sha256() { shasum -a 256 "$1" | awk '{ print $1 }'; }

usage() {
    cat <<'EOF'
Usage: extract-disc.command --game IMAGE --assets-dir DIR --setup-cli PATH [--workspace DIR]

Extracts a user-owned One Piece Grand Adventure GameCube disc image into DIR. The image must
be the release a projects/*/recomp.yml in the workspace (default: this script's repository)
pins (GOQEAF). The final layout is DIR/main.dol and DIR/DATA (the disc's sys/ and files/).
Existing data is left untouched unless the complete new extraction passes its checks.
PATH is the opga-recomp-setup binary, which reads the disc image itself (disc-info, extract-disc).
EOF
}

game=""
assets_dir=""
setup_cli=""
workspace=$(cd "$script_dir/../.." && pwd)
while (($#)); do
    case "$1" in
        --workspace) workspace=${2:-}; shift 2 ;;
        --game) game=${2:-}; shift 2 ;;
        --assets-dir) assets_dir=${2:-}; shift 2 ;;
        --setup-cli) setup_cli=${2:-}; shift 2 ;;
        -h|--help) usage; exit 0 ;;
        *) fail "unknown option: $1" ;;
    esac
done

[[ -f "$game" ]] || fail "disc image does not exist: $game"
[[ -n "$assets_dir" ]] || fail "--assets-dir is required"
[[ -x "$setup_cli" ]] || fail "opga-recomp-setup is not executable: $setup_cli"

assets_dir=$(mkdir -p "$assets_dir" && cd "$assets_dir" && pwd)

# The disc's game id selects the release, so an existing extraction is only reused for the same one.
printf 'OPGABUILD:STEP:validate-disc Checking the selected disc image\n'
disc_info=$("$setup_cli" disc-info --game "$game") || fail 'the disc image could not be read'
game_id=$(awk '/^Game ID: / { print $3; exit }' <<<"$disc_info")
[[ -n "$game_id" ]] || fail 'the disc header has no game ID'
project=$(opga_project_for_game "$workspace" "$game_id") ||
    fail "this disc is $game_id; only the NTSC-U release of One Piece Grand Adventure (GOQEAF) is supported"
expected_dol_sha256=$(opga_project_pin "$project" dol)
[[ -n "$expected_dol_sha256" ]] || fail "$project does not pin the clean $game_id main.dol digest"

# Files every later step needs, relative to the DATA root. files/opening.bnr is the GameCube banner the product icon
# is made from (OpgaRecomp.Setup.Common/ProductIcon.cs).
required_files=(sys/main.dol sys/boot.bin sys/fst.bin files/opening.bnr)
# The GameCube disc magic, big-endian at offset 0x1C of the disc header (sys/boot.bin).
gamecube_magic=c2339f3d

# Sorted "<size> <path>" of every extracted file; recorded at extraction, compared on reuse.
data_manifest() { (cd "$1" && find . -type f -print0 | LC_ALL=C sort -z | xargs -0 stat -f '%z %N'); }

if [[ -d "$assets_dir/DATA/files" && -f "$assets_dir/.data-manifest" && -f "$assets_dir/main.dol" ]] && \
   [[ $(sha256 "$assets_dir/main.dol") == "$expected_dol_sha256" ]] && \
   [[ "$(data_manifest "$assets_dir/DATA")" == "$(cat "$assets_dir/.data-manifest")" ]]; then
    printf 'OPGABUILD:STEP:disc-ready Reusing the verified extracted game files\n'
    exit 0
fi
scratch=$(mktemp -d "${TMPDIR:-/tmp}/opga-recomp-disc.XXXXXX")
cleanup() { rm -rf "$scratch"; }
trap cleanup EXIT

printf 'OPGABUILD:STEP:extract-disc Extracting the user-owned disc image\n'
# A GameCube disc has one file system: extract-disc writes its sys/ and files/ straight into the output directory.
data_root="$scratch/extracted"
"$setup_cli" extract-disc --game "$game" --out "$data_root"

for relative in "${required_files[@]}"; do
    [[ -f "$data_root/$relative" ]] || fail "the extracted disc is missing $relative"
done
dol="$data_root/sys/main.dol"
dol_sha=$(sha256 "$dol")
[[ $dol_sha == "$expected_dol_sha256" ]] || fail "main.dol does not match the clean $game_id image (expected $expected_dol_sha256, got $dol_sha)"
boot_id=$(head -c 6 "$data_root/sys/boot.bin")
[[ "$boot_id" == "$game_id" ]] || fail "sys/boot.bin names $boot_id, not $game_id"
boot_magic=$(od -An -tx1 -j 28 -N 4 "$data_root/sys/boot.bin" | tr -d ' \n')
[[ "$boot_magic" == "$gamecube_magic" ]] || fail "sys/boot.bin is not a GameCube disc header (magic $boot_magic, expected $gamecube_magic)"

# Stage beside the destination so the final replacement stays on one volume.
stage="$assets_dir/.extract-stage-$$"
rm -rf "$stage"
mkdir -p "$stage"
ditto "$data_root" "$stage/DATA"
ditto "$dol" "$stage/main.dol"
data_manifest "$stage/DATA" > "$stage/.data-manifest"

backup="$assets_dir/.previous-extraction-$(date +%Y%m%d-%H%M%S)"
if [[ -e "$assets_dir/DATA" || -e "$assets_dir/.data-manifest" || -e "$assets_dir/main.dol" ]]; then
    mkdir -p "$backup"
    for item in DATA .data-manifest main.dol; do
        if [[ -e "$assets_dir/$item" ]]; then mv "$assets_dir/$item" "$backup/$item"; fi
    done
fi
mv "$stage/DATA" "$assets_dir/DATA"
mv "$stage/.data-manifest" "$assets_dir/.data-manifest"
mv "$stage/main.dol" "$assets_dir/main.dol"
rmdir "$stage"
rm -rf "$backup"

printf 'OPGABUILD:STEP:disc-ready Verified and extracted the clean %s game files\n' "$game_id"
