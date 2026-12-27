#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Assemble a RAM-bootable iOS 26.6.2 (23G90) ZORNESP payload.img and Android boot.img.

Inputs are assembled cleanly from the from-scratch kernel build output, the
user-supplied iPhone18,1_26.6.2_23G90_Restore.ipsw, official UniXNU tools, and
uefi-zorn packaging scripts. Never pulls binaries from legacy r539/r473/v371 dirs.
"""

from __future__ import annotations

import argparse
import gzip
import hashlib
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys


REPO = Path(__file__).resolve().parents[1]
WORKSPACE = REPO.parent
FAT_SECTORS = 192 * 2048  # 192 MiB FAT32, 512-byte sectors/clusters
FAT_LABEL = b'ZORNESP    '
UEFI_FD_BYTES = 0x300000  # 3 MiB
MAX_KERNEL_BYTES = 160 * 1024 * 1024  # keep comfortable headroom inside 192 MiB FAT32

REQUIRED_TRUST_LABELS = (
    'wpa_supplicant',
    'poster_init',
    'native_metal',
    'zorn_audio',
)

DEFAULT_BOOT_ARGS = (
    'rootdev=md0 -v zorn_wdt=1 zorn26_prearmed_recovery=1 zorn26_trial_seconds={trial_seconds} '
    'zorn26_cpu_presenter=1 zorn26_software_accelerator=2 sample=0 '
    'zorn26_touch=1 zorn26_touch_pacing=1 zorn26_touch_continuous=1 zorn26_touch_record=1 '
    'zorn26_gpu_board_stage=1 zorn26_owned_clocks=1 zorn26_commanddb_resources=1 '
    'zorn26_commanddb_resources_only=1 zorn26_rsc_managed=1 zorn26_clock_prefix=1 '
    'zorn26_domain_prefix=1 zorn26_register_maps=1 zorn26_gpu_guarded_maps=1 '
    'zorn26_gpu_guarded_smmu_id=1 zorn26_gpu_guarded_smmu_reserve=1 '
    'zorn26_gpu_smmu_context_read=1 zorn26_gpu_guarded_gmu_clocks=1 '
    'zorn26_gpu_guarded_cx_timer=1 zorn26_gpu_cdc=1 zorn26_gpu_cpu_memory_prep=1 '
    'zorn26_gpu_gmu_context_image=1 zorn26_gpu_gmu_direct_seed=1 '
    'zorn26_gpu_masked_global_irq=1 zorn26_smmu_active_faults=1 '
    'zorn26_gmu_context_irq=1 zorn26_gmu_blocked_stream=1 zorn26_gmu_program_bank=1 '
    'zorn26_gmu_observe_reset=1 zorn26_gmu_deferred_valid=21 -g0 '
    'zorn26_data_write=1 launchd_unsecure_cache=1 zorn_mpss_boot=1 zmstop=180 zmro=2 zm32=1'
)


def sha256_file(path: Path) -> str:
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def verify_pe_aarch64(path: Path, label: str) -> None:
    data = path.read_bytes()
    if len(data) < 0x100 or data[:2] != b'MZ':
        raise ValueError(f'{label} is not a valid PE/COFF image (missing MZ): {path}')
    peoff = struct.unpack_from('<I', data, 0x3c)[0]
    if peoff + 6 > len(data) or data[peoff:peoff + 4] != b'PE\0\0':
        raise ValueError(f'{label} is not a valid PE/COFF image (missing PE\\0\\0): {path}')
    mach = struct.unpack_from('<H', data, peoff + 4)[0]
    if mach != 0xaa64:
        raise ValueError(f'{label} must be AArch64 (0xaa64), got {mach:#x}: {path}')


def verify_macho_arm64e(path: Path) -> None:
    sz = path.stat().st_size
    if sz > MAX_KERNEL_BYTES:
        raise ValueError(f'kernel.macho is too large for 192 MiB FAT32 payload: {sz} B (> {MAX_KERNEL_BYTES} B)')
    with path.open('rb') as f:
        hdr = struct.unpack('<IIII', f.read(16))
    if hdr != (0xfeedfacf, 0x100000c, 0xc0000002, 2):
        raise ValueError(f'Unexpected Mach-O arm64e header in {path}: {hdr}')


def auto_find_boot_efi(explicit: Path | None, unixnu: Path, uefi_dir: Path | None = None) -> Path:
    if explicit is not None:
        if not explicit.is_file():
            raise FileNotFoundError(f'--boot-efi not found: {explicit}')
        return explicit.resolve()
    cands: list[Path] = []
    if uefi_dir is not None:
        cands.append(uefi_dir / 'UniXNU.efi')
    cands.extend([
        WORKSPACE / 'out/zorn-ios26-from-scratch/uefi/UniXNU.efi',
        WORKSPACE / 'out/zorn/ios26-feasibility-20261107/build/ios-26.6.2-23G90/manager26-reference/Build/UniXNU/DEBUG_CLANGPDB/AARCH64/UniXNU.efi',
    ])
    for base in (WORKSPACE / 'out/zorn-official-27', WORKSPACE / 'out/zorn-official-ios27'):
        if base.is_dir():
            cands.extend(sorted(base.glob('zorn/*/*/package/Build/Out/AARCH64-DEBUG/UniXNU.efi')))
    cands.append(unixnu / 'package/Build/Out/AARCH64-DEBUG/UniXNU.efi')
    for c in cands:
        if c.is_file():
            return c.resolve()
    raise FileNotFoundError(
        'Could not locate UniXNU.efi (BOOTAA64.EFI). Build it with '
        'python3 UniXNU-zorn/scripts/build-zorn-ios26-uefi.py --targets all '
        'or pass --boot-efi <path/to/UniXNU.efi>.'
    )


def auto_find_darwinboot_efi(explicit: Path | None, unixnu: Path, uefi_dir: Path | None = None) -> Path:
    if explicit is not None:
        if not explicit.is_file():
            raise FileNotFoundError(f'--darwinboot-efi not found: {explicit}')
        return explicit.resolve()
    cands: list[Path] = []
    if uefi_dir is not None:
        cands.append(uefi_dir / 'DarwinBoot26.efi')
    cands.extend([
        WORKSPACE / 'out/zorn-ios26-from-scratch/uefi/DarwinBoot26.efi',
        WORKSPACE / 'out/zorn/ram12-darwinboot26/DarwinBoot26-ram12.efi',
        unixnu / 'build/DarwinBoot/DEBUG_CLANGPDB/AARCH64/DarwinBoot.efi',
    ])
    for c in cands:
        if c.is_file():
            return c.resolve()
    raise FileNotFoundError(
        'Could not locate DarwinBoot26.efi. Build it with '
        'python3 UniXNU-zorn/scripts/build-zorn-ios26-uefi.py --targets all '
        'or pass --darwinboot-efi <path>.'
    )


def auto_find_uefi_fd(explicit: Path | None, uefi_dir: Path | None = None) -> Path:
    if explicit is not None:
        if not explicit.is_file():
            raise FileNotFoundError(f'--uefi-fd not found: {explicit}')
        return explicit.resolve()
    cands: list[Path] = []
    if uefi_dir is not None:
        cands.append(uefi_dir / 'SILICIUM_UEFI.fd')
    cands.extend([
        WORKSPACE / 'out/zorn-ios26-from-scratch/uefi/SILICIUM_UEFI.fd',
        WORKSPACE / 'out/zorn/mpss-fd415/Build/zorn26Platform/DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd',
    ])
    zorn_out = WORKSPACE / 'out/zorn'
    if zorn_out.is_dir():
        cands.extend(sorted(zorn_out.glob('SILICIUM_UEFI*.fd'), reverse=True))
    for c in cands:
        if c.is_file():
            return c.resolve()
    raise FileNotFoundError(
        'Could not locate 3 MiB SILICIUM_UEFI.fd. Build it with '
        'python3 UniXNU-zorn/scripts/build-zorn-ios26-uefi.py --targets all '
        'or pass --uefi-fd <path>.'
    )


def validate_trustcache_bundle(bundle_path: Path, expected_cdhashes: list[str]) -> dict:
    data = bundle_path.read_bytes()
    if len(data) < 8:
        raise ValueError(f'Trustcache bundle too small: {bundle_path}')
    count = struct.unpack_from('<I', data, 0)[0]
    if count != 2:
        raise ValueError(f'Expected 2 trustcache modules, got {count}')
    starts = list(struct.unpack_from(f'<{count}I', data, 4)) + [len(data)]
    modules = [data[starts[i]:starts[i + 1]] for i in range(count)]
    entry_counts = []
    for idx, mod in enumerate(modules):
        if len(mod) < 24:
            raise ValueError(f'Truncated trustcache module {idx}')
        ver = struct.unpack_from('<I', mod, 0)[0]
        n = struct.unpack_from('<I', mod, 20)[0]
        if ver != 2 or len(mod) != 24 + n * 24:
            raise ValueError(f'Invalid v2 trustcache module {idx}: ver={ver} len={len(mod)} n={n}')
        hashes = [mod[24 + i * 24:24 + i * 24 + 20] for i in range(n)]
        if hashes != sorted(hashes) or len(set(hashes)) != len(hashes):
            raise ValueError(f'Trustcache module {idx} hashes are not strictly ascending')
        entry_counts.append(n)
    want = sorted(bytes.fromhex(h) for h in set(expected_cdhashes))
    got = [modules[1][24 + i * 24:24 + i * 24 + 20] for i in range(entry_counts[1])]
    if got != want:
        raise ValueError('Trustcache module[1] CDHashes do not match expected fresh build CDHashes')
    return {'modules': count, 'entries': entry_counts, 'bytes': len(data)}


def readback_fat_member(fat: Path, member: str, env: dict[str, str]) -> str:
    cmd = ['mcopy', '-i', str(fat), f'::/{member}', '-']
    with subprocess.Popen(cmd, stdout=subprocess.PIPE, env=env) as proc:
        digest = hashlib.file_digest(proc.stdout, 'sha256').hexdigest()
        if proc.wait() != 0:
            raise subprocess.CalledProcessError(proc.returncode, cmd)
    return digest


def verify_edk2_fat32(image: bytes) -> dict:
    sec = image[:512]
    if sec[0] != 0xeb or sec[0x1fe:0x200] != b'\x55\xaa':
        raise ValueError('Invalid FAT boot sector signature')
    if sec[0x47:0x52] != FAT_LABEL:
        raise ValueError(f'Unexpected FAT32 label at +0x47: {sec[0x47:0x52]!r}')
    if any(sec[0x1be + i * 16 + 4] != 0 for i in range(4)):
        raise ValueError('MBR partition table type is still set')
    bps = int.from_bytes(sec[0x0b:0x0d], 'little')
    spc = sec[0x0d]
    reserved = int.from_bytes(sec[0x0e:0x10], 'little')
    fats = sec[0x10]
    tot16 = int.from_bytes(sec[0x13:0x15], 'little')
    spf16 = int.from_bytes(sec[0x16:0x18], 'little')
    tot32 = int.from_bytes(sec[0x20:0x24], 'little')
    spf32 = int.from_bytes(sec[0x24:0x28], 'little')
    sectors = tot32 if tot16 == 0 else tot16
    if spf16 != 0 or fats == 0 or reserved == 0 or sectors != FAT_SECTORS or spf32 == 0 or bps != 512 or spc != 1:
        raise ValueError('FAT32 BPB mismatch for EDK2 Fat driver')
    clusters = (sectors - (reserved + fats * spf32)) // spc
    if clusters < 0xfff5:
        raise ValueError(f'Insufficient FAT32 clusters for EDK2: {clusters}')
    return {'sectors': sectors, 'clusters': clusters}


def verify_boot_img(boot_path: Path) -> dict:
    data = boot_path.read_bytes()
    if data[:8] != b'ANDROID!':
        raise ValueError(f'{boot_path} does not start with ANDROID! header')
    header_ver = struct.unpack_from('<I', data, 40)[0]
    if header_ver != 4:
        raise ValueError(f'Expected Android boot header v4, got {header_ver}')
    kernel_size = struct.unpack_from('<I', data, 8)[0]
    ramdisk_size = struct.unpack_from('<I', data, 12)[0]
    page_size = 4096
    kernel_off = page_size
    if kernel_off + kernel_size > len(data):
        raise ValueError('boot.img kernel payload truncated')
    k_blob = data[kernel_off:kernel_off + kernel_size]
    if k_blob[:2] == b'\x1f\x8b':
        decomp = gzip.decompress(k_blob)
    else:
        decomp = k_blob
    return {
        'bytes': len(data),
        'header_version': header_ver,
        'kernel_bytes': kernel_size,
        'ramdisk_bytes': ramdisk_size,
        'decompressed_bytes': len(decomp),
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, required=True, help='from-scratch build root (outputs go to <out>/boot)')
    parser.add_argument('--kernel', type=Path, default=None, help='path to kernel.macho (default <out>/kernel/kernel.macho)')
    parser.add_argument('--build-manifest', type=Path, default=None,
                        help='path to build-manifest.json (default <out>/kernel/build-manifest.json)')
    parser.add_argument('--ipsw', type=Path, default=WORKSPACE / 'iPhone18,1_26.6.2_23G90_Restore.ipsw',
                        help='user-supplied iPhone18,1_26.6.2_23G90_Restore.ipsw')
    parser.add_argument('--unixnu', type=Path, default=WORKSPACE / 'UniXNU', help='official UniXNU checkout')
    parser.add_argument('--uefi-zorn', type=Path, default=WORKSPACE / 'uefi-zorn', help='uefi-zorn checkout')
    parser.add_argument('--boot-efi', type=Path, default=None, help='path to UniXNU.efi (BOOTAA64.EFI)')
    parser.add_argument('--darwinboot-efi', type=Path, default=None, help='path to DarwinBoot26.efi')
    parser.add_argument('--uefi-fd', type=Path, default=None, help='path to 3 MiB SILICIUM_UEFI.fd')
    parser.add_argument('--boot-manifest-hash', type=str, default=None,
                        help='optional 96-hex SHA-384 Preboot hash for /chosen/boot-manifest-hash')
    parser.add_argument('--root-image-sha256', type=str, default=None,
                        help='optional 64-hex OS root image SHA-256 override')
    parser.add_argument('--root-window-hex', type=str, default=None,
                        help='optional 40-hex zorn26,root-window override')
    parser.add_argument('--trial-seconds', type=int, default=300,
                        help='watchdog recovery timeout (60..1800 seconds, default 300)')
    parser.add_argument('--allow-partial-trust', action='store_true',
                        help='allow fewer than 4 CDHashes in build-manifest.json')
    parser.add_argument('--no-pre-dxe-watchdog', action='store_true',
                        help='disable --pre-dxe-watchdog (NOT recommended for hardware tests)')
    args = parser.parse_args()

    if not (60 <= args.trial_seconds <= 1800):
        parser.error('--trial-seconds must be in 60..1800')

    out_root = args.out.resolve()
    boot_dir = out_root / 'boot'
    boot_dir.mkdir(parents=True, exist_ok=True)
    kernel = (args.kernel or (out_root / 'kernel/kernel.macho')).resolve()
    build_manifest_path = (args.build_manifest or (out_root / 'kernel/build-manifest.json')).resolve()
    ipsw = args.ipsw.resolve()
    unixnu = args.unixnu.resolve()
    uefi_zorn = args.uefi_zorn.resolve()

    if not kernel.is_file():
        raise FileNotFoundError(f'Missing kernel.macho: {kernel}')
    if not build_manifest_path.is_file():
        raise FileNotFoundError(f'Missing build-manifest.json: {build_manifest_path}')
    if not ipsw.is_file():
        raise FileNotFoundError(f'Missing iPhone18,1_26.6.2_23G90_Restore.ipsw: {ipsw}')

    verify_macho_arm64e(kernel)
    uefi_dir = out_root / 'uefi'
    boot_efi = auto_find_boot_efi(args.boot_efi, unixnu, uefi_dir)
    darwinboot_efi = auto_find_darwinboot_efi(args.darwinboot_efi, unixnu, uefi_dir)
    uefi_fd = auto_find_uefi_fd(args.uefi_fd, uefi_dir)
    verify_pe_aarch64(boot_efi, 'BOOTAA64.EFI')
    verify_pe_aarch64(darwinboot_efi, 'DarwinBoot26.efi')
    if uefi_fd.stat().st_size != UEFI_FD_BYTES:
        raise ValueError(f'Expected 3 MiB SILICIUM_UEFI.fd ({UEFI_FD_BYTES} B), got {uefi_fd.stat().st_size} B')

    print(f'[package] kernel={kernel} ({kernel.stat().st_size} B)', flush=True)
    print(f'[package] boot_efi={boot_efi}', flush=True)
    print(f'[package] darwinboot_efi={darwinboot_efi}', flush=True)
    print(f'[package] uefi_fd={uefi_fd}', flush=True)

    # 1. Build extended-trustcache.bundle from user IPSW + fresh CDHashes
    build_manifest = json.loads(build_manifest_path.read_text())
    trust_map = build_manifest.get('trust_cdhashes') or {}
    cdhashes: list[str] = []
    missing_labels: list[str] = []
    for label in REQUIRED_TRUST_LABELS:
        val = trust_map.get(label)
        if isinstance(val, str) and re.fullmatch(r'[0-9a-f]{40}', val):
            cdhashes.append(val)
        else:
            missing_labels.append(label)
    if missing_labels and not args.allow_partial_trust:
        raise RuntimeError(f'Missing required fresh CDHash(es) in {build_manifest_path}: {missing_labels}')

    tc_dir = boot_dir / 'trustcache'
    tc_dir.mkdir(parents=True, exist_ok=True)
    print('[package] extracting static 23G90 trustcache from IPSW', flush=True)
    subprocess.run([
        sys.executable, '-B', str(REPO / 'scripts/prepare-zorn-trustcache.py'),
        '--ios26', '--ipsw', str(ipsw), '--output', str(tc_dir),
    ], check=True)
    base_tc = tc_dir / 'original-static-23g90.bundle'
    ext_tc = boot_dir / 'extended-trustcache.bundle'
    subprocess.run([
        sys.executable, '-B', str(unixnu / 'scripts/trust-append-module.py'),
        str(base_tc), str(ext_tc), *cdhashes,
    ], check=True)
    tc_info = validate_trustcache_bundle(ext_tc, cdhashes)
    print(f'[package] trustcache PASS: {ext_tc} ({tc_info})', flush=True)

    # 2. Build kernel.macho.adt cleanly from open-source K80 hardware spec
    adt = boot_dir / 'kernel.macho.adt'
    adt_cmd = [
        sys.executable, '-B', str(REPO / 'scripts/build-zorn-ios26-adt.py'),
        '--output', str(adt),
    ]
    if args.boot_manifest_hash:
        adt_cmd.extend(['--boot-manifest-hash', args.boot_manifest_hash])
    if args.root_image_sha256:
        adt_cmd.extend(['--root-image-sha256', args.root_image_sha256])
    if args.root_window_hex:
        adt_cmd.extend(['--root-window-hex', args.root_window_hex])
    subprocess.run(adt_cmd, check=True)

    # 3. Emit unixnu.toml
    menu = boot_dir / 'unixnu.toml'
    boot_args = DEFAULT_BOOT_ARGS.format(trial_seconds=args.trial_seconds)
    menu.write_text(
        'version = 1\n'
        '[boot]\n'
        'timeout = 0\n'
        'default = "zorn26-from-scratch"\n'
        'connect_all = false\n'
        'on_return = "reset"\n'
        'return_timeout = 1\n'
        '[kits]\n'
        'autoload = false\n'
        '[[driver]]\n'
        'path = "Drivers/DarwinBoot26.efi"\n'
        'connect = false\n'
        '[[entry]]\n'
        'id = "zorn26-from-scratch"\n'
        f'title = "K80 iOS 26.6.2 (23G90) From-Scratch; Recovery{args.trial_seconds}s"\n'
        'type = "xnu"\n'
        'path = "Payloads/kernel.macho"\n'
        f'args = "{boot_args}"\n'
    )

    # 4. Assemble 192 MiB FAT32 payload.img
    fat = boot_dir / 'payload.img'
    fat.unlink(missing_ok=True)
    m_env = dict(os.environ, MTOOLS_SKIP_CHECK='1', TZ='UTC')
    subprocess.run([
        'mformat', '-C', '-F', '-c', '1', '-T', str(FAT_SECTORS),
        '-v', 'ZORNESP', '-N', '53484e47', '-i', str(fat), '::',
    ], env=m_env, check=True)
    for d in ('EFI', 'EFI/BOOT', 'EFI/UniXNU', 'EFI/UniXNU/Drivers', 'EFI/UniXNU/Payloads'):
        subprocess.run(['mmd', '-i', str(fat), f'::/{d}'], env=m_env, check=True)

    members = [
        ('EFI/BOOT/BOOTAA64.EFI', boot_efi),
        ('EFI/UniXNU/Drivers/DarwinBoot26.efi', darwinboot_efi),
        ('EFI/UniXNU/unixnu.toml', menu),
        ('EFI/UniXNU/Payloads/kernel.macho', kernel),
        ('EFI/UniXNU/Payloads/kernel.macho.adt', adt),
        ('EFI/UniXNU/Payloads/kernel.macho.trustcache', ext_tc),
    ]
    for fat_path, src in members:
        subprocess.run(['mcopy', '-i', str(fat), '-Q', str(src), f'::/{fat_path}'], env=m_env, check=True)

    # Verify exact readback SHA-256 of every FAT member
    verified_members = {}
    for fat_path, src in members:
        want_sha = sha256_file(src)
        got_sha = readback_fat_member(fat, fat_path, m_env)
        if got_sha != want_sha:
            raise RuntimeError(f'FAT readback SHA-256 mismatch for {fat_path}: {got_sha} != {want_sha}')
        verified_members[fat_path] = {'bytes': src.stat().st_size, 'sha256': want_sha}

    # Patch ZORNGHWD + ZORNTPWR markers on primary and backup boot sectors; clear MBR table
    pre_dxe = not args.no_pre_dxe_watchdog
    markers = struct.pack('<8sII8sII', b'ZORNGHWD', 1, 0xfffffffe, b'ZORNTPWR', 1, 0xfffffffe)
    with fat.open('r+b') as vol:
        hdr = vol.read(512)
        bps, _, reserved = struct.unpack_from('<HBH', hdr, 0x0b)
        backup, = struct.unpack_from('<H', hdr, 0x32)
        if bps != 512 or hdr[-2:] != b'\x55\xaa' or not (0 < backup < reserved):
            raise ValueError('Invalid FAT32 backup boot sector metadata')
        for off in (0, backup * bps):
            if pre_dxe:
                vol.seek(off + 0x180)
                vol.write(markers)
            vol.seek(off + 0x1be)
            vol.write(bytes(64))

    fat_info = verify_edk2_fat32(fat.read_bytes())
    print(f'[package] FAT32 PASS: {fat} ({fat.stat().st_size} B, {fat_info["clusters"]} clusters, 6/6 readback OK)', flush=True)

    # 5. Pack final Android boot.img via uefi-zorn/scripts/package-zorn-boot.py
    boot_img = boot_dir / 'boot.img'
    pack_cmd = [
        sys.executable, '-B', str(uefi_zorn / 'scripts/package-zorn-boot.py'),
    ]
    if pre_dxe:
        pack_cmd.append('--pre-dxe-watchdog')
    pack_cmd.extend(['--ramdisk', str(fat), '--fd', str(uefi_fd), '-o', str(boot_img)])
    subprocess.run(pack_cmd, check=True)
    boot_info = verify_boot_img(boot_img)

    manifest = {
        'profile': 'ios-26.6.2-23G90',
        'boot_args': boot_args,
        'trial_seconds': args.trial_seconds,
        'pre_dxe_watchdog': pre_dxe,
        'ram_only': True,
        'device_tested': False,
        'trustcache': {
            'path': str(ext_tc),
            'sha256': sha256_file(ext_tc),
            'cdhashes': {k: trust_map.get(k) for k in REQUIRED_TRUST_LABELS},
            **tc_info,
        },
        'adt': {
            'path': str(adt),
            'bytes': adt.stat().st_size,
            'sha256': sha256_file(adt),
            'boot_manifest_hash_set': bool(args.boot_manifest_hash),
        },
        'uefi_fd': {'path': str(uefi_fd), 'bytes': uefi_fd.stat().st_size, 'sha256': sha256_file(uefi_fd)},
        'payload': {'path': str(fat), 'bytes': fat.stat().st_size, 'sha256': sha256_file(fat), **fat_info},
        'boot': {'path': str(boot_img), 'sha256': sha256_file(boot_img), **boot_info},
        'verified_members': verified_members,
    }
    manifest_out = boot_dir / 'package-manifest.json'
    manifest_out.write_text(json.dumps(manifest, indent=2) + '\n')
    print(f'[package] PASS: {boot_img} ({boot_info["bytes"]} B, sha256={manifest["boot"]["sha256"][:16]}...)', flush=True)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
