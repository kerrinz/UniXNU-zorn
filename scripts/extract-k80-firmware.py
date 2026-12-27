#!/usr/bin/env python3
"""Read-only K80 (zorn) proprietary firmware extractor for iOS 26.6.2 (23G90) builds.

Extracts the exact GPU, Iris video, and Wi-Fi firmware blobs required by
scripts/build-zorn-ios26-kernel.py from either:
  1. The user's own unlocked Redmi K80 in Recovery (--adb-serial, strictly read-only
     mount of vendor/odm/modem; never touches Android userdata or boot), OR
  2. Local extracted MIUI/HyperOS partition directories (--vendor-dir, --odm-dir,
     --modem-dir) plus optional linux-firmware WCN7850 files (--linux-fw-dir or
     --fetch-linux-wifi-fw).

No proprietary binaries are distributed by this repository; all outputs remain
local to --out (gitignored).
"""
from __future__ import annotations

import argparse
import hashlib
import io
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import urllib.request

REPO = Path(__file__).resolve().parents[1]
GPU_PINS_FILE = REPO / 'native/gpu-owned/firmware-pins.json'

LINUX_FW_BASE = 'https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git/plain/ath12k/WCN7850/hw2.0'
LINUX_FW_FILES = ('amss.bin', 'm3.bin', 'board-2.bin')

VENDOR_FILES = {
    'gpu/gmu_gen70900.bin': 'firmware/gmu_gen70900.bin',
    'gpu/gen70900_sqe.fw': 'firmware/gen70900_sqe.fw',
    'gpu/gen70900_aqe.fw': 'firmware/gen70900_aqe.fw',
}
ODM_FILES = {
    'gpu/gen70900_zap.mbn': 'firmware/gen70900_zap.mbn',
    'iris/vpu33_4v.mbn': 'firmware/vpu33_4v.mbn',
}
MODEM_FILES = {
    'wifi/regdb.bin': 'image/kiwi/regdb.bin',
    'wifi/k80-amss.bin': 'image/kiwi/amss.bin',
    'wifi/k80-m3.bin': 'image/kiwi/phy_ucode20.elf',
}


def sha256_file(path: Path) -> str:
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def adb_extract_partition(serial: str, dev_path: str, fs_type: str,
                          mapping: dict[str, str], out_dir: Path,
                          tag: str) -> list[str]:
    """Mount a K80 partition strictly read-only in Recovery and stream selected files."""
    src_paths = list(mapping.values())
    quoted_paths = ' '.join(f'"{p}"' for p in src_paths)
    shell_cmd = (
        f'set -eu; '
        f'[ "$(getprop ro.product.device)" = zorn ]; '
        f'mp=/tmp/zorn-fw-ro-{tag}-$$; '
        f'mkdir -p "$mp"; '
        f'mounted=0; '
        f'cleanup() {{ if [ "$mounted" = 1 ]; then umount "$mp" || true; fi; rmdir "$mp" 2>/dev/null || true; }}; '
        f'trap cleanup EXIT; '
        f'mount -t {fs_type} -o ro {dev_path} "$mp"; '
        f'mounted=1; '
        f'existing=""; '
        f'for f in {quoted_paths}; do '
        f'  if [ -f "$mp/$f" ] && [ ! -L "$mp/$f" ]; then existing="$existing $f"; fi; '
        f'done; '
        f'[ -n "$existing" ]; '
        f'tar -C "$mp" -cf - $existing'
    )
    raw = subprocess.check_output(['adb', '-s', serial, 'exec-out', 'sh', '-c', shell_cmd], timeout=60)
    extracted: list[str] = []
    rev_map = {v: k for k, v in mapping.items()}
    with tarfile.open(fileobj=io.BytesIO(raw), mode='r:') as tf:
        for member in tf.getmembers():
            name = member.name.lstrip('./')
            dest_rel = rev_map.get(name)
            if not dest_rel or not member.isfile():
                continue
            dest = out_dir / dest_rel
            dest.parent.mkdir(parents=True, exist_ok=True)
            src_f = tf.extractfile(member)
            assert src_f is not None
            dest.write_bytes(src_f.read())
            extracted.append(dest_rel)
    return extracted


def copy_local_partition(root_dir: Path, mapping: dict[str, str], out_dir: Path) -> list[str]:
    copied: list[str] = []
    for dest_rel, src_rel in mapping.items():
        # Try exact path or basename fallback
        cands = [root_dir / src_rel, root_dir / Path(src_rel).name]
        found = next((c for c in cands if c.is_file()), None)
        if found is None:
            continue
        dest = out_dir / dest_rel
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(found, dest)
        copied.append(dest_rel)
    return copied


def fetch_linux_wifi_fw(wifi_dir: Path) -> None:
    wifi_dir.mkdir(parents=True, exist_ok=True)
    for name in LINUX_FW_FILES:
        dest = wifi_dir / name
        if dest.is_file() and dest.stat().st_size > 0:
            continue
        url = f'{LINUX_FW_BASE}/{name}'
        print(f'[wifi-fw] downloading {url} -> {dest}', flush=True)
        req = urllib.request.Request(url, headers={'User-Agent': 'UniXNU-zorn-firmware-extractor'})
        with urllib.request.urlopen(req, timeout=60) as resp:
            data = resp.read()
        tmp = dest.with_suffix(dest.suffix + '.part')
        tmp.write_bytes(data)
        tmp.replace(dest)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--out', type=Path, required=True, help='output directory for extracted firmware')
    parser.add_argument('--adb-serial', type=str, default=None,
                        help='Redmi K80 ADB serial in Recovery (strictly read-only extraction)')
    parser.add_argument('--slot', choices=('_a', '_b'), default=None,
                        help='device slot override (default: read ro.boot.slot_suffix)')
    parser.add_argument('--vendor-dir', type=Path, default=None, help='local extracted vendor partition dir')
    parser.add_argument('--odm-dir', type=Path, default=None, help='local extracted odm partition dir')
    parser.add_argument('--modem-dir', type=Path, default=None, help='local extracted modem partition dir')
    parser.add_argument('--linux-fw-dir', type=Path, default=None,
                        help='local dir containing linux-firmware WCN7850 amss.bin, m3.bin, board-2.bin')
    parser.add_argument('--fetch-linux-wifi-fw', action='store_true',
                        help='download public linux-firmware ath12k/WCN7850/hw2.0/{amss.bin,m3.bin,board-2.bin}')
    args = parser.parse_args()

    out_dir = args.out.resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    for sub in ('gpu', 'wifi', 'iris'):
        (out_dir / sub).mkdir(parents=True, exist_ok=True)

    if not args.adb_serial and not any((args.vendor_dir, args.odm_dir, args.modem_dir, args.linux_fw_dir)):
        parser.error('Provide --adb-serial <serial> (K80 in Recovery) or local partition dirs (--vendor-dir / --odm-dir / --modem-dir)')

    extracted: list[str] = []
    if args.adb_serial:
        serial = args.adb_serial
        dev = subprocess.check_output(['adb', '-s', serial, 'shell', 'getprop ro.product.device'], text=True, timeout=15).strip()
        if dev != 'zorn':
            raise SystemExit(f'Refusing non-zorn device: ro.product.device={dev!r}')
        slot = args.slot or subprocess.check_output(
            ['adb', '-s', serial, 'shell', 'getprop ro.boot.slot_suffix'], text=True, timeout=15).strip()
        if slot not in ('_a', '_b'):
            raise SystemExit(f'Unexpected slot suffix: {slot!r}')
        print(f'[extract] Redmi K80 ({serial}, slot {slot}) read-only Recovery extraction', flush=True)
        extracted += adb_extract_partition(serial, f'/dev/block/mapper/vendor{slot}', 'erofs', VENDOR_FILES, out_dir, 'vendor')
        extracted += adb_extract_partition(serial, f'/dev/block/mapper/odm{slot}', 'erofs', ODM_FILES, out_dir, 'odm')
        extracted += adb_extract_partition(serial, f'/dev/block/by-name/modem{slot}', 'vfat', MODEM_FILES, out_dir, 'modem')
    else:
        if args.vendor_dir:
            extracted += copy_local_partition(args.vendor_dir.resolve(), VENDOR_FILES, out_dir)
        if args.odm_dir:
            extracted += copy_local_partition(args.odm_dir.resolve(), ODM_FILES, out_dir)
        if args.modem_dir:
            extracted += copy_local_partition(args.modem_dir.resolve(), MODEM_FILES, out_dir)

    wifi_dir = out_dir / 'wifi'
    if args.linux_fw_dir:
        lfw = args.linux_fw_dir.resolve()
        for name in LINUX_FW_FILES:
            cands = [lfw / name, lfw / 'ath12k/WCN7850/hw2.0' / name]
            found = next((c for c in cands if c.is_file()), None)
            if found:
                shutil.copy2(found, wifi_dir / name)
                extracted.append(f'wifi/{name}')
    if args.fetch_linux_wifi_fw:
        fetch_linux_wifi_fw(wifi_dir)
        for name in LINUX_FW_FILES:
            if (wifi_dir / name).is_file():
                extracted.append(f'wifi/{name}')

    # If m3.bin wasn't provided by linux-firmware, K80 modem_a phy_ucode20.elf is byte-identical.
    if not (wifi_dir / 'm3.bin').is_file() and (wifi_dir / 'k80-m3.bin').is_file():
        shutil.copy2(wifi_dir / 'k80-m3.bin', wifi_dir / 'm3.bin')

    gpu_pins = json.loads(GPU_PINS_FILE.read_text()) if GPU_PINS_FILE.is_file() else {}
    pin_by_name = {Path(v['path']).name: v for v in gpu_pins.values()}

    required = [
        'gpu/gmu_gen70900.bin',
        'gpu/gen70900_sqe.fw',
        'gpu/gen70900_aqe.fw',
        'gpu/gen70900_zap.mbn',
        'iris/vpu33_4v.mbn',
        'wifi/regdb.bin',
        'wifi/amss.bin',
        'wifi/m3.bin',
        'wifi/board-2.bin',
    ]
    manifest: dict[str, dict] = {}
    missing: list[str] = []
    for rel in required:
        fp = out_dir / rel
        if not fp.is_file():
            missing.append(rel)
            continue
        digest = sha256_file(fp)
        entry = {'bytes': fp.stat().st_size, 'sha256': digest}
        pin = pin_by_name.get(fp.name)
        if pin:
            entry['matches_k80_pin'] = (digest == pin['sha256'] and entry['bytes'] == pin['bytes'])
        manifest[rel] = entry

    (out_dir / 'firmware-manifest.json').write_text(json.dumps({
        'device': 'zorn',
        'extracted': sorted(set(extracted)),
        'files': manifest,
        'missing': missing,
    }, indent=2) + '\n')

    print(f'[extract] wrote {out_dir / "firmware-manifest.json"}', flush=True)
    for rel, info in manifest.items():
        pin_note = ''
        if 'matches_k80_pin' in info:
            pin_note = ' [pin OK]' if info['matches_k80_pin'] else ' [differs from reference pin]'
        print(f'  OK   {rel:26s} {info["bytes"]:9d} B  {info["sha256"][:16]}...{pin_note}')
    if missing:
        print(f'  WARN missing {len(missing)} file(s): {", ".join(missing)}')
        if any(m.startswith('wifi/') for m in missing):
            print('       hint: pass --fetch-linux-wifi-fw or --linux-fw-dir <linux-firmware/ath12k/WCN7850/hw2.0>')
        return 1

    print('\nReady for scripts/build-zorn-ios26-kernel.py:')
    print(f'  --gpu-fw {out_dir / "gpu"} --wifi-fw {out_dir / "wifi"} --iris-fw {out_dir / "iris/vpu33_4v.mbn"}')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
