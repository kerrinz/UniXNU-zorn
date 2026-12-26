#!/usr/bin/env bash
# Validate the two concrete K80 profiles with the upstream format-2 resolver.
set -euo pipefail
device=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
upstream="$device/../UniXNU"
output=${1:?usage: bash scripts/check-package-profiles.sh /path/to/new-output}
revision=ccd2dc1b4e25d518e007812f39ce375164c8cebe
profile=ios-26.6.2-23G90

if [[ $(git -C "$upstream" rev-parse HEAD) != "$revision" ]]; then
    echo "Preflight requires a separate sibling UniXNU checkout at $revision" >&2
    exit 1
fi
profile_dir="$upstream/profiles/os/$profile"
profile_source="$device/profiles/os/$profile/profile.toml"
mkdir -p "$profile_dir" "$output"
if [[ ! -e "$profile_dir/profile.toml" && ! -L "$profile_dir/profile.toml" ]]; then
    (set -o noclobber; cat "$profile_source" > "$profile_dir/profile.toml")
fi
cmp "$profile_source" "$profile_dir/profile.toml"
cmp "$device/scripts/package.sh" "$upstream/templates/package.sh"

# Ensure the opt-in 23G90 release hook stays aligned with the pinned upstream revision.
grep -qx "revision=$revision" "$device/scripts/prepare-ios26-release.sh" || {
    echo "scripts/prepare-ios26-release.sh does not pin revision=$revision" >&2
    exit 1
}
backend_patch="$device/patches/unixnu-release/board-release-backend.patch"
if ! git -C "$upstream" apply --check "$backend_patch" 2>/dev/null; then
    git -C "$upstream" apply --reverse --check "$backend_patch"
fi

export PYTHONDONTWRITEBYTECODE=1
for target in ipados-17.7.11-21H461 ipados-27.0.1-24A446 ios-27.0.1-24A446-v57ap "$profile"; do
    "$device/scripts/package.sh" --no-deps --check --os "$target" --out "$output"
    python3 "$upstream/unixnu" status -D "$device" --os "$target" --out "$output" --json > "$output/$target.json"
done

python3 - "$output" <<'PY'
import json
from pathlib import Path
import sys

root = Path(sys.argv[1])
for profile, product, build, config, pages, patches in (
    ('ipados-17.7.11-21H461', 'iPad7,1', '21H461', 'zorn_union_defconfig', 4096, 157),
    ('ipados-27.0.1-24A446', 'iPad17,3', '24A446', 'zorn_ipados27_defconfig', 16384, 109),
    ('ios-27.0.1-24A446-v57ap', 'iPhone18,3', '24A446', 'zorn_ios27_defconfig', 16384, 106),
    ('ios-26.6.2-23G90', 'iPhone18,1', '23G90', 'zorn_ios26_defconfig', 16384, 0),
):
    status = json.loads((root / f'{profile}.json').read_text())
    board = status['board']
    inputs = (board['board']['os_profile'], board['ipsw']['product'], board['ipsw']['build'],
              status['configuration'], board['arch']['page_size'], len(status['patch_order']))
    if not status['configured'] or inputs != (profile, product, build, config, pages, patches):
        sys.exit(f'{profile}: unexpected resolved profile: {inputs}')
    if profile == 'ipados-27.0.1-24A446':
        prelink = board['kernel'].get('prelink', {})
        if (board['arch']['name'] != 'arm64e' or
                board['os'].get('xnu_version') != '12377.121.6' or
                prelink.get('kernelcache_sha256') != '38e6d9fa5f789b8228f4617ef4c6d2a3fd8ab564abdc9b62920f1db53fc1780a'):
            sys.exit(f'{profile}: unexpected XnuPrelink configuration: {board["os"]} {prelink}')
    if profile == 'ios-27.0.1-24A446-v57ap':
        prelink = board['kernel'].get('prelink', {})
        if (board['arch']['name'] != 'arm64e' or
                board['os'].get('xnu_version') != '12377.121.6' or
                prelink.get('kernelcache_sha256') != '349c4692a6a85df0d396681f28d2d48dc04b95c6d60df0f94d84501e3d0c57e3'):
            sys.exit(f'{profile}: unexpected XnuPrelink configuration: {board["os"]} {prelink}')
    if profile == 'ios-26.6.2-23G90' and (board['arch']['name'] != 'arm64e' or
            any(key in board for key in ('userdata', 'payload', 'adt')) or 'prelink' in board['kernel']):
        sys.exit(f'{profile}: inherited incompatible ABI or board inputs')
    print(f'PASS {profile}: {product}/{build}, {config}, {pages} byte CPU pages, {patches} generic patches')
PY
