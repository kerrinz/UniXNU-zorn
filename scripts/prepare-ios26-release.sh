#!/usr/bin/env bash
# Prepare an isolated sibling UniXNU checkout for the exact K80 OS profile.
set -euo pipefail

usage() {
    cat <<'EOF'
Usage: bash scripts/prepare-ios26-release.sh [--unixnu PATH]

Options:
  --unixnu PATH  Path to an isolated UniXNU checkout at the pinned revision
                 (overrides UNIXNU_ROOT; defaults to ../UniXNU).
  -h, --help     Show this help text and exit.
EOF
}

device=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
upstream="${UNIXNU_ROOT:-$device/../UniXNU}"
revision=39364ec9148c9d761b64ca0d9921b1d45ea25c18
profile=ios-26.6.2-23G90
patch="$device/patches/unixnu-release/board-release-backend.patch"

while [[ $# -gt 0 ]]; do
    case "$1" in
        -h|--help)
            usage
            exit 0
            ;;
        --unixnu)
            [[ $# -ge 2 ]] || { echo "error: --unixnu requires a path" >&2; exit 2; }
            upstream="$2"
            shift 2
            ;;
        --unixnu=*)
            upstream="${1#*=}"
            shift
            ;;
        *)
            echo "error: unknown option: $1" >&2
            usage >&2
            exit 2
            ;;
    esac
done

upstream=$(cd "$upstream" && pwd)

[[ $(git -C "$upstream" rev-parse HEAD) == "$revision" ]] || {
    echo "Use an isolated sibling UniXNU checkout at $revision" >&2
    exit 1
}
cmp "$device/scripts/package.sh" "$upstream/templates/package.sh"

profile_file="$upstream/profiles/os/$profile/profile.toml"
source_profile="$device/profiles/os/$profile/profile.toml"
mkdir -p "$(dirname "$profile_file")"
if [[ -e "$profile_file" || -L "$profile_file" ]]; then
    cmp "$source_profile" "$profile_file"
else
    (set -o noclobber; cat "$source_profile" > "$profile_file")
fi

if git -C "$upstream" apply --check "$patch" 2>/dev/null; then
    git -C "$upstream" apply "$patch"
else
    git -C "$upstream" apply --reverse --check "$patch"
fi
