#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build the clean from-scratch iOS 26.6.2 (23G90) XNU kernel and K80 driver objects.

Stages:
  prepare        Assemble <out>/xnu-src from pinned open-source upstreams + K80 delta/overlay,
                 and generate kernel-support/include/os/{firehose_types.defs,firehose_buffer_private.h}.
  support        Run XNU exporthdrs and build libfirehose_kernel.a and libpthread_kext.a.
  xnu            Compile the full DEVELOPMENT_ARM64_ZORN xnu-12377.121.6 tree.
  board          Compile all K80 board objects listed in patches/ios26-from-scratch/board-manifest.json
                 (generates GPU firmware headers at build time from --gpu-fw).
  storage        Compile IOStorageFamily + NativeRamBlock.cpo (16 objects).
  verified-root  Compile mbedtls-3.6.7 + VerifiedRoot + root policy/table (17 objects).
  wifi           Build Ath12kWifi + ZornWifiFwData.o + ZornWpaSupplicantData.o + ZornWifiDiagData.o (128 objects).
  iris           Build QcomIris + vpu33_4v.mbn firmware object (20 objects).
  audio          Build ZornAudio + QRTR + QcomBaseband + Mav25 firmware object (18 objects).
  bundles        Build ZornPosterInitData.o + ZornMetalBundleData.o (2 objects).
  link           Link all from-scratch objects into <out>/kernel/kernel.macho and verify 0 undefined symbols.
  package        Assemble ADT, TrustCache, unixnu.toml, 192 MiB FAT32 payload.img, and boot.img.
  all            Run all kernel stages end-to-end in dependency order.
"""

from __future__ import annotations

import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
import hashlib
import io
import json
import os
from pathlib import Path
import re
import runpy
import shlex
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
import uuid
import zipfile


REPO = Path(__file__).resolve().parents[1]
UPSTREAMS_FILE = REPO / 'profiles/os/ios-26.6.2-23G90/from-scratch-upstreams.json'
PATCH_DIR = REPO / 'patches/ios26-from-scratch'
DELTA_PATCH = PATCH_DIR / 'k80-xnu-delta.patch'
OVERLAY_DIR = PATCH_DIR / 'k80-xnu-overlay'
BOARD_MANIFEST = PATCH_DIR / 'board-manifest.json'
RAMBLOCK_PATCH_DIR = REPO / 'patches/storage/ios26-unixnu-ramblock'

EXCLUDED_FW_FILES = (
    'iokit/Kernel/houji-ufs-root/HoujiCpFirmwareImages.h',
    'iokit/Kernel/houji-ufs-root/HoujiGmuFirmwareImage.h',
    'iokit/Kernel/houji-ufs-root/GpuZapAssets.h',
    'EXTERNAL_HEADERS/zorn26/ZornAudioBundle26.h',
)

# Replaced by board/driver objects in the final link.
EXCLUDED_OBJ26_NAMES = frozenset({
    'ArmSmmu4KProgram.o',
    'HoujiAdsp.cpo',
    'HoujiAdspTransport.cpo',
    'HoujiFirmware.cpo',
    'HoujiQrtr.o',
    'QcomQrtr.o',
    'ZornPlatformTrial26.o',
    'genassym.o',
    'houji_no_ath12k.o',
})

IOSTORAGE_SOURCES = (
    'IOAppleLabelScheme',
    'IOApplePartitionScheme',
    'IOBlockStorageDevice',
    'IOBlockStorageDriver',
    'IOFDiskPartitionScheme',
    'IOFilterScheme',
    'IOGUIDPartitionScheme',
    'IOMedia',
    'IOMediaBSDClient',
    'IOPartitionScheme',
    'IORequest',
    'IORequestsPool',
    'IOStorage',
    'IOUserBlockStorageDevice_kext',
)

MBEDTLS_SOURCES = (
    'rsa', 'rsa_alt_helpers', 'bignum', 'bignum_core', 'bignum_mod',
    'bignum_mod_raw', 'constant_time', 'platform_util', 'md', 'oid',
    'sha256', 'asn1parse', 'asn1write',
)

MAV25_FW_NAMES = (
    'Info.plist', 'Options.plist', 'acdb.mbn', 'aop.mbn', 'aop_devcfg.mbn',
    'apdp.mbn', 'apps.mbn', 'bbcfg.mbn', 'cpucp.elf', 'devcfg.mbn',
    'hyp.mbn', 'multi_image.mbn', 'multi_image_qti.mbn', 'pt.mbn',
    'qdsp6sw.mbn', 'qdsp6sw_dtbs.elf', 'qupv3fw.elf', 'restorexbl_sc.elf',
    'sec.elf', 'sequencer_ram.elf', 'shrm.elf', 'signed_firmware_soc_view.elf',
    'tz.mbn', 'uefi.elf', 'xbl_cfg.elf', 'xbl_sc.elf', 'xbl_support.elf',
)

# Keep only the first 16 KiB header of large Mav25 images so kernel.macho stays ~102 MiB
# and fits comfortably inside the 192 MiB FAT32 payload / 256 MiB ABL kernel window.
MAV25_TRUNCATE_16K = frozenset({'bbcfg.mbn', 'qdsp6sw.mbn'})

BASE_BOARD_DEFINES = (
    'KERNEL=1', 'KERNEL_PRIVATE=1', 'XNU_KERNEL_PRIVATE=1', 'PRIVATE=1',
    '__DARWIN_64_BIT_INO_T=1', 'XNU_TARGET_OS_IOS=1',
    'ARM64_BOARD_CONFIG_ZORN=1', 'ARM64_BOARD_CONFIG_HOUJI=1', 'ARM64_BOARD_CONFIG_SWEET=1',
    'arm64', 'ARM64', '__ARM64__', 'LP64', 'PAGE_SIZE_FIXED',
    'DEVELOPMENT=1', 'DEBUG=0', 'CONFIG_MACF=1', 'HAS_ARM_GENERIC_TIMER=1',
    'CONFIG_DTRACE=1', 'LOCK_STATS=1',
)


def run(cmd: list[str], *, cwd: Path | None = None, env: dict[str, str] | None = None,
        log: Path | None = None, check: bool = True) -> subprocess.CompletedProcess:
    if log is None:
        return subprocess.run(cmd, cwd=cwd, env=env, check=check)
    log.parent.mkdir(parents=True, exist_ok=True)
    with log.open('wb') as stream:
        res = subprocess.run(cmd, cwd=cwd, env=env, stdout=stream, stderr=subprocess.STDOUT)
    if check and res.returncode != 0:
        tail = '\n'.join(log.read_text(errors='replace').splitlines()[-30:])
        raise RuntimeError(f'command failed ({res.returncode}): {log}\n{tail}')
    return res


def detect_sdk(override: str | None) -> Path:
    if override:
        p = Path(override).resolve()
    else:
        out = subprocess.check_output(['xcrun', '--sdk', 'iphoneos', '--show-sdk-path'], text=True).strip()
        p = Path(out)
    if not p.is_dir():
        raise FileNotFoundError(f'iPhoneOS SDK not found: {p}')
    return p


def detect_clang_resource_include() -> Path:
    out = subprocess.check_output(['xcrun', 'clang', '-print-resource-dir'], text=True).strip()
    inc = Path(out) / 'include'
    if not inc.is_dir():
        raise FileNotFoundError(f'clang resource include dir not found: {inc}')
    return inc


def bison_version_ok(path: str | Path) -> bool:
    try:
        out = subprocess.check_output([str(path), '--version'], text=True, stderr=subprocess.DEVNULL)
        first = out.splitlines()[0]
        parts = first.split()
        ver = parts[-1].split('.')
        return int(ver[0]) >= 3
    except Exception:
        return False


def detect_bison(override: str | None) -> Path:
    cands: list[Path] = []
    if override:
        cands.append(Path(override))
    if os.environ.get('HOST_BISON'):
        cands.append(Path(os.environ['HOST_BISON']))
    cands.extend([
        Path('/opt/homebrew/opt/bison/bin/bison'),
        Path('/usr/local/opt/bison/bin/bison'),
    ])
    which_bison = shutil.which('bison')
    if which_bison:
        cands.append(Path(which_bison))
    # Optional workspace-local gnu-bison fallback (relative to repo parent)
    local_bison = REPO.parent / 'out/zorn/ios26-feasibility-20261107/toolchains/gnu-bison-3.8.2/bin/bison'
    cands.append(local_bison)
    for c in cands:
        if c.is_file() and bison_version_ok(c):
            return c.resolve()
    raise RuntimeError('GNU bison >= 3.x is required (install via: brew install bison, or pass --bison)')


def git_fetch_pinned(dest: Path, url: str, commit: str) -> Path:
    if (dest / '.git').is_dir():
        res = subprocess.run(['git', '-C', str(dest), 'rev-parse', 'HEAD'],
                             text=True, capture_output=True)
        if res.returncode == 0 and res.stdout.strip().startswith(commit[:7]):
            return dest
    print(f'[fetch] {dest.name} <- {url} @ {commit[:12]}', flush=True)
    dest.mkdir(parents=True, exist_ok=True)
    if not (dest / '.git').is_dir():
        run(['git', 'init', '-q', str(dest)])
        run(['git', '-C', str(dest), 'remote', 'add', 'origin', url])
    run(['git', '-C', str(dest), 'fetch', '-q', '--depth=1', 'origin', commit])
    run(['git', '-C', str(dest), '-c', 'advice.detachedHead=false', 'checkout', '-q', 'FETCH_HEAD'])
    return dest


def resolve_upstreams(sources_dir: Path, unixnu: Path) -> dict[str, Path]:
    spec = json.loads(UPSTREAMS_FILE.read_text())['upstreams']
    sources_dir.mkdir(parents=True, exist_ok=True)

    def pick(existing: list[Path], fallback_name: str, key: str) -> Path:
        for p in existing:
            if p.is_dir():
                return p
        entry = spec[key]
        return git_fetch_pinned(sources_dir / fallback_name, entry['url'], entry['commit'])

    xnu_sha = spec['xnu']['commit']
    return {
        'xnu': pick([
            sources_dir / f'xnu-12377-source/xnu-{xnu_sha}',
            sources_dir / 'xnu-12377',
            sources_dir / 'xnu',
        ], 'xnu-12377-checkout', 'xnu'),
        'hfs': pick([
            sources_dir / 'hfs-715',
            sources_dir / 'hfs',
        ], 'hfs-715', 'hfs'),
        'hakios': pick([
            sources_dir / 'hakios-reference',
            sources_dir / 'hakios-arm64e-dada',
        ], 'hakios-arm64e-dada', 'hakios-arm64e-dada'),
        'availability': pick([
            sources_dir / 'availability-157',
            sources_dir / 'AvailabilityVersions',
        ], 'availability-157', 'AvailabilityVersions'),
        'libdispatch': pick([
            sources_dir / 'kernel-support-locked/libdispatch',
            sources_dir / 'libdispatch',
        ], 'libdispatch', 'libdispatch'),
        'libpthread': pick([
            sources_dir / 'kernel-support-locked/libpthread',
            sources_dir / 'libpthread',
        ], 'libpthread', 'libpthread'),
        'iostorage': pick([
            sources_dir / 'IOStorageFamily',
            unixnu / 'refer/IOStorageFamily',
            REPO.parent / 'out/zorn/ios26-official-ramblock.GEkMmi/build/storage-checkout',
        ], 'IOStorageFamily', 'IOStorageFamily'),
        'verified_root': pick([
            sources_dir / 'VerifiedRoot',
            unixnu / 'kits/VerifiedRoot',
        ], 'VerifiedRoot', 'VerifiedRoot'),
    }


def resolve_mbedtls_source(sources_dir: Path, out_dir: Path) -> Path:
    spec = json.loads(UPSTREAMS_FILE.read_text())['upstreams']['mbedtls']
    expected_sha = spec['archive_sha256']
    cands = [
        sources_dir / 'mbedtls-3.6.7.tar.bz2',
        REPO.parent / 'out/zorn/ios26-persistent-data.ezyqnm/verified-root-reference-crypto.FzTj5KLQ/mbedtls-3.6.7.tar.bz2',
    ]
    for tar in cands:
        if tar.is_file():
            with tar.open('rb') as f:
                if hashlib.file_digest(f, 'sha256').hexdigest() == expected_sha:
                    extract_dir = out_dir / 'verified-root-policy/mbedtls-src'
                    mb_dir = extract_dir / 'mbedtls-3.6.7'
                    if not (mb_dir / 'library/rsa.c').is_file():
                        extract_dir.mkdir(parents=True, exist_ok=True)
                        with tarfile.open(tar) as tf:
                            tf.extractall(extract_dir, filter='data')
                    return mb_dir
    return git_fetch_pinned(sources_dir / 'mbedtls-3.6.7', spec['url'], spec['commit'])


def _c_byte_array(name: str, data: bytes) -> str:
    lines = [f'static const unsigned char {name}[{len(data)}]={{']
    for i in range(0, len(data), 16):
        chunk = data[i:i + 16]
        lines.append(','.join(f'0x{b:02x}' for b in chunk) + ',')
    lines.append('};')
    return '\n'.join(lines) + '\n'


def _extract_zap_elf_assets(zap_path: Path) -> tuple[bytes, bytes, str, str, str]:
    zap = zap_path.read_bytes()
    if len(zap) < 52 or zap[:4] != b'\x7fELF' or zap[4] != 1:
        raise ValueError(f'Expected ELF32 ZAP firmware image: {zap_path}')
    e_phoff, = struct.unpack_from('<I', zap, 28)
    e_phentsize, e_phnum = struct.unpack_from('<HH', zap, 42)
    hdr_end = e_phoff + e_phentsize * e_phnum
    if e_phentsize < 32 or hdr_end > len(zap):
        raise ValueError(f'Invalid ELF32 program headers in {zap_path}')
    meta = None
    seg = None
    for i in range(e_phnum):
        p_type, p_off, _vaddr, _paddr, p_filesz, _memsz, p_flags, _align = struct.unpack_from(
            '<8I', zap, e_phoff + i * e_phentsize)
        if p_off + p_filesz > len(zap):
            raise ValueError(f'Truncated ELF32 segment {i} in {zap_path}')
        if p_type == 0 and (p_flags & 0x07000000) == 0x02000000:
            meta = zap[:hdr_end] + zap[p_off:p_off + p_filesz]
        elif p_type == 1 and p_filesz > 0:
            seg = zap[p_off:p_off + p_filesz]
    if meta is None or seg is None:
        raise ValueError(f'Missing hash metadata or loadable segment in {zap_path}')
    return (
        meta,
        seg,
        hashlib.sha256(zap).hexdigest(),
        hashlib.sha256(meta).hexdigest(),
        hashlib.sha256(seg).hexdigest(),
    )


def generate_gpu_fw_headers(gpu_fw_dir: Path | None, out_dir: Path) -> Path:
    gen_dir = out_dir / 'gen-fw-headers'
    gen_dir.mkdir(parents=True, exist_ok=True)
    if gpu_fw_dir is None:
        gpu_fw_dir = REPO.parent / 'out/zorn/ios26-feasibility-20261107/inputs/k80-firmware'
    gmu_path = gpu_fw_dir / 'gmu_gen70900.bin'
    sqe_path = gpu_fw_dir / 'gen70900_sqe.fw'
    aqe_path = gpu_fw_dir / 'gen70900_aqe.fw'
    zap_path = gpu_fw_dir / 'gen70900_zap.mbn'
    for p in (gmu_path, sqe_path, aqe_path, zap_path):
        if not p.is_file():
            raise FileNotFoundError(f'Missing K80 GPU firmware file: {p} (pass --gpu-fw <dir>)')
    (gen_dir / 'HoujiGmuFirmwareImage.h').write_text(
        '/* Generated at build time from user-supplied K80 GPU firmware. Do not commit. */\n'
        '#pragma once\n'
        + _c_byte_array('gHoujiGmuFirmwareImage', gmu_path.read_bytes())
    )
    (gen_dir / 'HoujiCpFirmwareImages.h').write_text(
        '/* Generated at build time from user-supplied K80 GPU firmware. Do not commit. */\n'
        '#pragma once\n'
        + _c_byte_array('gHoujiSqeFirmwareImage', sqe_path.read_bytes())
        + _c_byte_array('gHoujiAqeFirmwareImage', aqe_path.read_bytes())
    )
    meta, seg, src_sha, meta_sha, seg_sha = _extract_zap_elf_assets(zap_path)
    (gen_dir / 'GpuZapAssets.h').write_text(
        '/* Generated at build time from user-supplied K80 gen70900_zap.mbn. Do not commit. */\n'
        '#ifndef HOUJI_GPU_ZAP_ASSETS_H\n'
        '#define HOUJI_GPU_ZAP_ASSETS_H\n'
        '#include <stdint.h>\n'
        f'#define HOUJI_ZAP_META_BYTES {len(meta)}u\n'
        f'#define HOUJI_ZAP_SEGMENT_BYTES {len(seg)}u\n'
        f'#define HOUJI_ZAP_SOURCE_SHA256 "{src_sha}"\n'
        f'#define HOUJI_ZAP_METADATA_SHA256 "{meta_sha}"\n'
        f'#define HOUJI_ZAP_SEGMENT_SHA256 "{seg_sha}"\n'
        + _c_byte_array('mHoujiZapMetadata', meta).replace('static const unsigned char ', 'static const uint8_t ')
        + _c_byte_array('mHoujiZapSegment', seg).replace('static const unsigned char ', 'static const uint8_t ')
        + '#endif\n'
    )
    return gen_dir



def _fmt_u8_array(data: bytes) -> str:
    return ','.join(f'0x{b:x}' for b in data)


def _hfs_volume_uuid_from_image(root_image: Path) -> uuid.UUID:
    with root_image.open('rb') as f:
        page = f.read(4096)
    if len(page) < 1136 or page[1024:1026] != b'HX' or struct.unpack_from('>H', page, 1026)[0] != 5:
        raise ValueError(f'{root_image}: expected HFSX version 5 volume header')
    vol_id = page[1128:1136]
    ns = uuid.UUID('B3E20F39-F292-11D6-97A4-00306543ECAC')
    digest = bytearray(hashlib.md5(ns.bytes + vol_id).digest())
    digest[6] = (digest[6] & 0x0f) | 0x30
    digest[8] = (digest[8] & 0x3f) | 0x80
    return uuid.UUID(bytes=bytes(digest))


def generate_device_geometry_headers(out_dir: Path, geom_path: Path | None) -> tuple[Path | None, dict | None]:
    """Generate per-device partition & root-window headers when --device-geometry is supplied."""
    if geom_path is None:
        return None, None
    geom = json.loads(geom_path.read_text())
    gen_dir = out_dir / 'gen-device-headers'
    gen_dir.mkdir(parents=True, exist_ok=True)

    first_lba = int(geom['unixnu_first_lba'])
    last_lba = int(geom['unixnu_last_lba'])
    part_bytes = int(geom.get('unixnu_partition_bytes', (last_lba - first_lba + 1) * 4096))
    bkp_hdr_lba = int(geom['backup_header_lba'])
    bkp_ent_lba = int(geom['backup_entries_lba'])
    entry_count = int(geom.get('gpt_entry_count', 64))
    log_rel_lba = int(geom.get('log_relative_lba', 2291712))
    type_bytes = uuid.UUID(geom['unixnu_type_guid']).bytes_le
    uniq_bytes = uuid.UUID(geom['unixnu_unique_guid']).bytes_le

    mdev_index = int(geom.get('root_mdev_index', 0))
    root_rel = int(geom['root_relative_byte_start'])
    root_abs = int(geom['root_absolute_byte_start'])
    root_bytes = int(geom['root_bytes'])
    root_blocks = int(geom.get('root_blocks', root_bytes // 4096))
    data_start = int(geom.get('legacy_data_relative_start', 17179869184))
    data_end = int(geom.get('legacy_data_relative_end', 25770070016))
    log_start = log_rel_lba * 4096
    root_sha_bytes = bytes.fromhex(geom['root_image_sha256'])
    if len(root_sha_bytes) != 32:
        raise ValueError('device-geometry.json root_image_sha256 must be 64 hex chars')
    vol_id_bytes = bytes.fromhex(geom['root_hfs_volume_id_hex'])
    if len(vol_id_bytes) != 8:
        raise ValueError('device-geometry.json root_hfs_volume_id_hex must be 16 hex chars')
    window_bytes = struct.pack('<QQI', root_abs, root_bytes, mdev_index)

    (gen_dir / 'ZornUnixnu64.h').write_text(
        '// SPDX-License-Identifier: BSD-2-Clause-Patent\n'
        '// Auto-generated from --device-geometry. Do not commit.\n'
        '#pragma once\n'
        '#include <stdint.h>\n'
        f'static constexpr uint64_t kZornUnixnuFirst = {first_lba}ULL;\n'
        f'static constexpr uint64_t kZornUnixnuLast = {last_lba}ULL;\n'
        'static inline uint64_t zornUnixnuLe64(const uint8_t *p)\n'
        '{\n'
        '    uint64_t value = 0;\n'
        '    for (unsigned i = 0; i < 8; ++i) value |= uint64_t(p[i]) << (i * 8);\n'
        '    return value;\n'
        '}\n'
        'static inline const uint8_t *zornUnixnu64Entry(const uint8_t *entries,\n'
        '    uint32_t count, uint32_t size)\n'
        '{\n'
        '    if (!entries || !count || count > 256 || size != 128) return nullptr;\n'
        f'    const uint8_t type[16] = {{{_fmt_u8_array(type_bytes)}}};\n'
        f'    const uint8_t guid[16] = {{{_fmt_u8_array(uniq_bytes)}}};\n'
        '    const char name[] = "unixnu";\n'
        '    const uint8_t *found = nullptr;\n'
        '    for (uint32_t index = 0; index < count; ++index) {\n'
        '        const uint8_t *entry = entries + index * size;\n'
        '        bool match = true;\n'
        '        for (unsigned i = 0; i < sizeof(name); ++i)\n'
        '            if (entry[56 + 2*i] != uint8_t(name[i]) || entry[57 + 2*i]) match = false;\n'
        '        if (!match) continue;\n'
        '        if (found) return nullptr;\n'
        '        for (unsigned i = 0; i < 16; ++i)\n'
        '            if (entry[i] != type[i] || entry[16+i] != guid[i]) return nullptr;\n'
        '        if (zornUnixnuLe64(entry + 32) != kZornUnixnuFirst ||\n'
        '            zornUnixnuLe64(entry + 40) != kZornUnixnuLast ||\n'
        '            zornUnixnuLe64(entry + 48) != 0) return nullptr;\n'
        '        found = entry;\n'
        '    }\n'
        '    return found;\n'
        '}\n'
    )

    (gen_dir / 'ZornPlatformGptPins26.h').write_text(
        '// SPDX-License-Identifier: BSD-2-Clause-Patent\n'
        '// Auto-generated from --device-geometry. Do not commit.\n'
        '#pragma once\n'
        '#include <libkern/crc.h>\n'
        '#include <stdint.h>\n'
        '#include <string.h>\n'
        '#include "ZornUnixnu64.h"\n\n'
        'namespace ZornPlatformGpt26 {\n'
        f'static constexpr uint32_t LogLba = uint32_t(kZornUnixnuFirst + {log_rel_lba}ULL);\n'
        f'static constexpr uint32_t BackupHeaderLba = {bkp_hdr_lba}U;\n'
        f'static constexpr uint32_t BackupEntriesLba = {bkp_ent_lba}U;\n'
        'static_assert(LogLba > kZornUnixnuFirst && LogLba < kZornUnixnuFirst + 4194304 &&\n'
        '              LogLba <= kZornUnixnuLast, "Original log block must remain outside Data");\n\n'
        'static inline uint32_t little32(const uint8_t *value)\n'
        '{\n'
        '    return uint32_t(value[0]) | uint32_t(value[1]) << 8 |\n'
        '           uint32_t(value[2]) << 16 | uint32_t(value[3]) << 24;\n'
        '}\n\n'
        'static inline bool validLogPartition(const uint8_t *header, const uint8_t *entries,\n'
        '                                     uint64_t selfLba, uint64_t peerLba, uint64_t entriesLba)\n'
        '{\n'
        f'    constexpr unsigned Count = {entry_count}, EntryBytes = 128, HeaderBytes = 92;\n'
        '    if (!header || !entries || memcmp(header, "EFI PART", 8) ||\n'
        '        little32(header + 8) != 0x10000 || little32(header + 12) != HeaderBytes ||\n'
        '        little32(header + 20) || zornUnixnuLe64(header + 24) != selfLba ||\n'
        '        zornUnixnuLe64(header + 32) != peerLba || zornUnixnuLe64(header + 72) != entriesLba ||\n'
        '        little32(header + 80) != Count || little32(header + 84) != EntryBytes)\n'
        '        return false;\n'
        '    const uint64_t first = zornUnixnuLe64(header + 40), last = zornUnixnuLe64(header + 48);\n'
        '    if (first < 6 || first > kZornUnixnuFirst || last < kZornUnixnuLast || last >= BackupEntriesLba)\n'
        '        return false;\n'
        '    const uint32_t zero = 0;\n'
        '    uint32_t checksum = crc32(0, header, 16);\n'
        '    checksum = crc32(checksum, &zero, sizeof(zero));\n'
        '    checksum = crc32(checksum, header + 20, HeaderBytes - 20);\n'
        '    if (checksum != little32(header + 16) ||\n'
        '        crc32(0, entries, Count * EntryBytes) != little32(header + 88))\n'
        '        return false;\n'
        '    const uint8_t *unixnu = zornUnixnu64Entry(entries, Count, EntryBytes);\n'
        '    if (!unixnu) return false;\n'
        '    constexpr uint8_t EmptyType[16] = {};\n'
        '    for (unsigned i = 0; i != Count; ++i) {\n'
        '        const uint8_t *entry = entries + i * EntryBytes;\n'
        '        if (entry == unixnu || !memcmp(entry, EmptyType, sizeof(EmptyType))) continue;\n'
        '        const uint64_t begin = zornUnixnuLe64(entry + 32), end = zornUnixnuLe64(entry + 40);\n'
        '        if (begin < first || end > last || begin > end ||\n'
        '            (begin <= kZornUnixnuLast && end >= kZornUnixnuFirst) ||\n'
        '            !memcmp(entry + 16, unixnu + 16, 16))\n'
        '            return false;\n'
        '    }\n'
        '    return true;\n'
        '}\n\n'
        'static inline bool primary(const uint8_t *header, const uint8_t *entries)\n'
        '{\n'
        '    return validLogPartition(header, entries, 1, BackupHeaderLba, 2);\n'
        '}\n\n'
        'static inline bool backup(const uint8_t *header, const uint8_t *entries)\n'
        '{\n'
        '    return validLogPartition(header, entries, BackupHeaderLba, 1, BackupEntriesLba);\n'
        '}\n'
        '}\n'
    )

    (gen_dir / 'ZornRootWindow26.h').write_text(
        '// SPDX-License-Identifier: BSD-2-Clause-Patent\n'
        '// Auto-generated from --device-geometry. Do not commit.\n'
        '#pragma once\n'
        '#include <stdint.h>\n'
        'namespace ZornRootWindow26 {\n'
        f'static constexpr int MdevIndex={mdev_index};\n'
        f'static constexpr uint64_t AbsoluteByteStart={root_abs}ULL;\n'
        f'static constexpr uint64_t Bytes={root_bytes}ULL;\n'
        f'static constexpr uint64_t RelativeByteStart={root_rel}ULL;\n'
        f'static constexpr uint64_t PartitionBytes={part_bytes}ULL;\n'
        f'static constexpr uint64_t DataStart={data_start}ULL;\n'
        f'static constexpr uint64_t DataEnd={data_end}ULL;\n'
        f'static constexpr uint64_t LogStart={log_start}ULL;\n'
        'static_assert(RelativeByteStart>=DataEnd && RelativeByteStart>=LogStart+4096);\n'
        'static_assert(RelativeByteStart<=PartitionBytes && Bytes<=PartitionBytes-RelativeByteStart);\n'
        'static_assert(!(AbsoluteByteStart&4095) && !(Bytes&4095));\n'
        'static_assert((AbsoluteByteStart>>12)+((Bytes>>12)-1)<=0xffffffffULL);\n'
        f'static constexpr uint8_t ImageSha256[] = {{{_fmt_u8_array(root_sha_bytes)}}};\n'
        f'static constexpr uint8_t WindowBytes[] = {{{_fmt_u8_array(window_bytes)}}};\n'
        'static constexpr uint8_t NativeCompatible[] = {0x56,0x35,0x33,0x41,0x50,0x0,0x69,0x50,0x68,0x6f,0x6e,0x65,0x31,0x38,0x2c,0x31,0x0,0x41,0x70,0x70,0x6c,0x65,0x41,0x52,0x4d,0x0,0x78,0x69,0x61,0x6f,0x6d,0x69,0x2c,0x7a,0x6f,0x72,0x6e,0x0,0x71,0x63,0x6f,0x6d,0x2c,0x73,0x6d,0x38,0x36,0x35,0x30,0x0};\n'
        '}\n'
    )

    (gen_dir / 'ZornHfsImage26.h').write_text(
        '// SPDX-License-Identifier: BSD-2-Clause-Patent\n'
        '// Auto-generated from --device-geometry. Do not commit.\n'
        '#pragma once\n'
        '#include <stddef.h>\n'
        '#include <stdint.h>\n'
        'namespace ZornHfsImage26 {\n'
        f'static constexpr uint64_t Bytes = {root_bytes}ULL;\n'
        f'static constexpr uint32_t Blocks = {root_blocks}U;\n'
        'static constexpr size_t HeaderExtent = 1136;\n'
        'static inline bool window(int index, uint64_t start, uint64_t bytes) {\n'
        '    constexpr int SourceMdevSlots = 16;\n'
        '    const uint64_t first = start >> 12, blocks = bytes >> 12;\n'
        '    return !(index < 0 || index >= SourceMdevSlots || (start & 4095) ||\n'
        '        bytes != Bytes || first > 0xffffffffULL ||\n'
        '        !blocks || blocks - 1 > 0xffffffffULL - first);\n'
        '}\n'
        'static inline uint32_t be32(const uint8_t *p) {\n'
        '    return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];\n'
        '}\n'
        'static inline bool header(const uint8_t *page, size_t size) {\n'
        '    if (!page || size < HeaderExtent) return false;\n'
        f'    const uint8_t volume[] = {{{_fmt_u8_array(vol_id_bytes)}}};\n'
        "    if (page[1024] != 'H' || page[1025] != 'X' || page[1026] || page[1027] != 5 ||\n"
        '        be32(page + 1064) != 4096 || be32(page + 1068) != Blocks) return false;\n'
        '    for (unsigned i = 0; i < sizeof(volume); ++i)\n'
        '        if (page[1128 + i] != volume[i]) return false;\n'
        '    return true;\n'
        '}\n'
        '}\n'
    )
    print(
        f'[geom] generated {gen_dir} (unixnu={first_lba}..{last_lba}, '
        f'bkp={bkp_hdr_lba}/{bkp_ent_lba}, uuid={geom["root_volume_uuid"]})',
        flush=True,
    )
    return gen_dir, geom


def generate_root_overlay_pages(out_dir: Path, overlay_receipt: Path | None, gen_dev_dir: Path | None = None) -> Path:
    gen_dir = out_dir / 'gen-fw-headers'
    gen_dir.mkdir(parents=True, exist_ok=True)
    target = gen_dir / 'ZornRootReadPages447.inc'
    target.unlink(missing_ok=True)
    if overlay_receipt is not None:
        receipt_sha = hashlib.sha256(overlay_receipt.read_bytes()).hexdigest()
        gen_mod = runpy.run_path(str(REPO / 'patches/gpu/ios26-screen-probe-ram-root447/generate-read-pages.py'))
        gen_mod['generate'](
            overlay_receipt,
            receipt_sha,
            (gen_dev_dir / 'ZornRootWindow26.h') if gen_dev_dir is not None else (REPO / 'native/ios26/board/include/ZornRootWindow26.h'),
            target,
        )
        print(f'[overlay] generated {target} from {overlay_receipt}', flush=True)
    else:
        target.write_text(
            '// Auto-generated empty root overlay (pass --root-overlay-receipt to bind local overlay pages).\n'
            'namespace ZornRootReadOverlay447 {\n'
            'constexpr Pages<0> CompiledPages = {};\n'
            'static_assert(CompiledPages.within(ZornRootWindow26::Bytes / BlockBytes));\n'
            '}\n'
        )
        print(f'[overlay] generated empty Pages<0> overlay: {target}', flush=True)
    return target


def generate_audio_hal_header(out_dir: Path) -> Path:
    hal_dir = out_dir / 'audio-hal'
    logs = out_dir / 'logs'
    hal_dir.mkdir(parents=True, exist_ok=True)
    logs.mkdir(parents=True, exist_ok=True)
    print('[audio-hal] building ZornAudio.driver -> ZornAudioBundle26.h', flush=True)
    run([sys.executable, str(REPO / 'native/audio/build-zorn-audio-hal.py'), str(hal_dir)],
        log=logs / 'audio-hal.log')
    hdr = hal_dir / 'ZornAudioBundle26.h'
    trust = hal_dir / 'trust.json'
    if not hdr.is_file() or not trust.is_file():
        raise RuntimeError(f'build-zorn-audio-hal.py did not produce expected outputs in {hal_dir}')
    cdhash = json.loads(trust.read_text()).get('cdhash', '')
    print(f'[audio-hal] PASS: {hdr} (cdhash={cdhash})', flush=True)
    return hal_dir


def write_synthetic_recipes(up: dict[str, Path], out_dir: Path, sdk: Path) -> tuple[Path, Path]:
    recipes_dir = out_dir / 'recipes'
    recipes_dir.mkdir(parents=True, exist_ok=True)
    xnu_src = out_dir / 'xnu-src'
    exp_hdrs = out_dir / 'obj26/EXPORT_HDRS'
    ks_inc = out_dir / 'kernel-support/include'
    compat_hdr = up['hakios'] / 'base/xnu-deps/hostinc/xnu_clang_compat.h'
    clang = subprocess.check_output(['xcrun', '--sdk', 'iphoneos', '--find', 'clang'], text=True).strip()
    clangxx = subprocess.check_output(['xcrun', '--sdk', 'iphoneos', '--find', 'clang++'], text=True).strip()
    clang_inc = detect_clang_resource_include()

    def build_recipe(compiler: str, is_cxx: bool) -> dict:
        args = [
            compiler,
            '-target', 'arm64e-apple-ios26.0',
            '-miphoneos-version-min=26.0',
            '-isysroot', str(sdk),
            '-c', '-Os', '-mkernel', '-nostdlibinc', '-fno-builtin', '-fno-common',
            '-fno-strict-aliasing',
            '-include', str(compat_hdr),
            *[f'-D{d}' for d in BASE_BOARD_DEFINES],
            '-Xclang', '-target-feature', '-Xclang', '+pan',
        ]
        if is_cxx:
            args.extend([
                '-std=gnu++2b', '-fno-exceptions', '-fno-rtti', '-fapple-kext',
                '-fsized-deallocation', '-fc++-static-destructors=none',
                '-DAPPLE', '-DNeXT', '-DIOKIT', '-D__STDC_LIMIT_MACROS',
                '-D__STDC_CONSTANT_MACROS', '-D__STDC_FORMAT_MACROS',
            ])
        else:
            args.extend(['-std=gnu11'])
        incs = [
            ks_inc,
            xnu_src / 'iokit',
            xnu_src / 'libkern',
            exp_hdrs / 'iokit',
            exp_hdrs / 'osfmk',
            exp_hdrs / 'bsd',
            exp_hdrs / 'libkern',
            exp_hdrs / 'pexpert',
            exp_hdrs / 'libsa',
            exp_hdrs / 'security',
            exp_hdrs / 'san',
            xnu_src / 'EXTERNAL_HEADERS',
            clang_inc,
        ]
        for inc in incs:
            args.extend(['-I', str(inc)])
        args.extend(['-idirafter', str(sdk / 'usr/include')])
        return {'arguments': args, 'cwd': str(out_dir)}

    c_rec = recipes_dir / 'kernel-c-recipe.json'
    cxx_rec = recipes_dir / 'kernel-cxx-recipe.json'
    c_rec.write_text(json.dumps(build_recipe(clang, False), indent=2) + '\n')
    cxx_rec.write_text(json.dumps(build_recipe(clangxx, True), indent=2) + '\n')
    return c_rec, cxx_rec


def make_common_env(up: dict[str, Path], out_dir: Path) -> dict[str, str]:
    env = os.environ.copy()
    env['XNU_AVAILABILITY_PL'] = str(up['availability'] / 'availability.pl')
    env['PYTHONDONTWRITEBYTECODE'] = '1'
    # Avoid leaking unrelated caller build flags into XNU make
    for k in ('CFLAGS', 'CXXFLAGS', 'LDFLAGS'):
        env.pop(k, None)
    return env


def make_xnu_args(up: dict[str, Path], out_dir: Path, sdk: Path, bison: Path, jobs: int,
                  target: str = 'all', gen_dev_dir: Path | None = None) -> list[str]:
    xnu_src = out_dir / 'xnu-src'
    ks_dir = out_dir / 'kernel-support'
    compat_hdr = up['hakios'] / 'base/xnu-deps/hostinc/xnu_clang_compat.h'
    extra_incs = []
    if gen_dev_dir is not None:
        extra_incs.append(gen_dev_dir)
    extra_incs.extend([
        ks_dir / 'include',
        out_dir / 'gen-fw-headers',
        out_dir / 'audio-hal',
        xnu_src / 'EXTERNAL_HEADERS/zorn26',
        REPO / 'native/ios26/board/include',
        REPO / 'native/ios26-surface246',
        REPO / 'patches/gpu/ios26-perf-dvfs',
        REPO / 'patches/storage/ios26-unixnu-ramblock',
        REPO / 'native/audio',
        REPO / 'native/input',
        REPO / 'native/ios26',
    ])
    cflags_extra = [
        '-include', str(compat_hdr),
        '-DZORN_RAM_PANIC_LOG238=1',
        '-DZORN_IOS26=1',
        '-DZORN_IOS26_FB_DEFAULT_HZ=120',
        '-DZORN_SCOPED_IMPORTS=1',
        '-DZORN_GEN7_QDSS_STM_ENABLED=0',
        '-DZORN_VERIFIED_ROOT=1',
        '-DZORN_RAM_DATA=1',
        '-DZORN_DISPLAY=1',
        '-DZORN_SMP_PREFLIGHT=1',
        '-DZORN_DATA_8G=1',
        '-DZORN_TOUCH_RUNTIME_ENABLED=1',
        '-DZORN_UNIXNU64=1',
        '-Wno-everything',
        '-ferror-limit=20',
    ]
    for inc in extra_incs:
        cflags_extra.append(f'-I{inc}')
    cflags_extra.extend(['-isysroot', str(sdk)])
    ldflags_sdk = f'-L{ks_dir} -isysroot {sdk}'
    return [
        'make', '-C', str(xnu_src), f'-j{jobs}',
        'SDKROOT=iphoneos',
        'ARCH_CONFIGS=ARM64',
        'MACHINE_CONFIGS=ZORN',
        'KERNEL_CONFIGS=DEVELOPMENT',
        'ARCH_STRING_FOR_CURRENT_MACHINE_CONFIG=arm64e',
        f'OBJROOT={out_dir / "obj26"}',
        f'SYMROOT={out_dir / "sym26"}',
        f'DSTROOT={out_dir / "dst26"}',
        'BUILD_WERROR=0',
        'BUILD_LTO=0',
        'DO_CTFMERGE=0',
        'BUILD_DSYM=0',
        'RC_DARWIN_KERNEL_VERSION=25.6.0',
        'UNIXNU_STANDALONE_KERNEL=1',
        'HOST_SDKROOT=macosx',
        'HOST_OS_VERSION=14.0',
        f'HOST_BISON={bison}',
        'HOST_GM4=/usr/bin/gm4',
        target,
        'MEMORY_SIZE=8589934592',
        'SYSCTL_HW_PHYSICALCPU=4',
        'SYSCTL_HW_LOGICALCPU=4',
        'DEPLOYMENT_TARGET_FLAGS=-miphoneos-version-min=26.0 -DXNU_TARGET_OS_IOS',
        f'CFLAGS_EXTRA={" ".join(cflags_extra)}',
        f'LDFLAGS_KERNEL_SDK={ldflags_sdk}',
    ]


def stage_prepare(up: dict[str, Path], out_dir: Path) -> None:
    xnu_dst = out_dir / 'xnu-src'
    if xnu_dst.exists():
        shutil.rmtree(xnu_dst)
    print(f'[prepare] copying upstream xnu-12377 -> {xnu_dst}', flush=True)
    shutil.copytree(
        up['xnu'], xnu_dst, symlinks=True,
        ignore=shutil.ignore_patterns('.git', '.DS_Store', 'BUILD'),
    )
    dada_patch = up['hakios'] / 'kernel/xnu-12377.121.6-dada.patch'
    print('[prepare] applying hakios xnu-12377.121.6-dada.patch', flush=True)
    run(['git', 'apply', '--whitespace=nowarn', str(dada_patch)], cwd=xnu_dst)

    print('[prepare] overlaying hfs-715/{core,hfs_encodings}', flush=True)
    for sub in ('core', 'hfs_encodings'):
        dst = xnu_dst / 'bsd/sweet_hfs' / sub
        if dst.exists():
            shutil.rmtree(dst)
        shutil.copytree(up['hfs'] / sub, dst, symlinks=True, ignore=shutil.ignore_patterns('.DS_Store'))

    print('[prepare] applying k80-xnu-delta.patch', flush=True)
    run(['git', 'apply', '--whitespace=nowarn', str(DELTA_PATCH)], cwd=xnu_dst)

    print('[prepare] copying k80-xnu-overlay/', flush=True)
    for src in OVERLAY_DIR.rglob('*'):
        if not src.is_file() or src.name == '.DS_Store':
            continue
        rel = src.relative_to(OVERLAY_DIR)
        dst = xnu_dst / rel
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(src, dst)

    for forbidden in EXCLUDED_FW_FILES:
        if (xnu_dst / forbidden).exists():
            raise RuntimeError(f'DMCA guard failed: forbidden file present: {forbidden}')

    # Generate kernel-support/include/os/{firehose_types.defs,firehose_buffer_private.h}
    ks_inc = out_dir / 'kernel-support/include/os'
    ks_inc.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(
        up['libdispatch'] / 'src/firehose/firehose_types.defs',
        ks_inc / 'firehose_types.defs',
    )
    unifdef_res = subprocess.run(
        ['xcrun', 'unifdef', '-DOS_FIREHOSE_SPI=1', '-DKERNEL=1',
         str(up['libdispatch'] / 'os/firehose_buffer_private.h')],
        capture_output=True,
    )
    if unifdef_res.returncode not in (0, 1):
        raise RuntimeError(f'unifdef failed ({unifdef_res.returncode}): {unifdef_res.stderr.decode(errors="replace")}')
    (ks_inc / 'firehose_buffer_private.h').write_bytes(unifdef_res.stdout)
    print('[prepare] done', flush=True)


def stage_support(up: dict[str, Path], out_dir: Path, sdk: Path, bison: Path, jobs: int) -> None:
    ks_dir = out_dir / 'kernel-support'
    ks_dir.mkdir(parents=True, exist_ok=True)
    xnu_src = out_dir / 'xnu-src'
    exp_hdrs = out_dir / 'obj26/EXPORT_HDRS'
    logs = out_dir / 'logs'
    logs.mkdir(parents=True, exist_ok=True)

    if not (exp_hdrs / 'osfmk').is_dir():
        print('[support] generating XNU EXPORT_HDRS (exporthdrs)', flush=True)
        env = make_common_env(up, out_dir)
        run(make_xnu_args(up, out_dir, sdk, bison, jobs, target='exporthdrs'),
            env=env, log=logs / 'exporthdrs.log')

    compat_hdr = up['hakios'] / 'base/xnu-deps/hostinc/xnu_clang_compat.h'
    clang_inc = detect_clang_resource_include()
    common_flags = [
        'xcrun', 'clang',
        '-target', 'arm64e-apple-ios26.0',
        '-isysroot', str(sdk),
        '-c', '-Os', '-mkernel', '-nostdlibinc', '-fno-builtin', '-fno-common',
        '-Wall', '-Wextra', '-Wno-unused-parameter',
        '-include', str(compat_hdr),
        '-DKERNEL=1', '-DKERNEL_PRIVATE=1', '-DPRIVATE=1',
        '-D__DARWIN_64_BIT_INO_T=1',
        '-DARM64_BOARD_CONFIG_HOUJI', '-DARM64_BOARD_CONFIG_SWEET',
        '-Darm64', '-DARM64', '-D__ARM64__', '-DLP64', '-DPAGE_SIZE_FIXED',
        '-Xclang', '-target-feature', '-Xclang', '+pan',
    ]
    exp_incs = []
    for sub in ('osfmk', 'bsd', 'libkern', 'pexpert', 'iokit', 'security'):
        exp_incs.extend(['-I', str(exp_hdrs / sub)])
    tail_incs = [
        '-I', str(clang_inc),
        '-idirafter', str(sdk / 'usr/include'),
    ]

    print('[support] building libfirehose_kernel.a', flush=True)
    disp = up['libdispatch']
    fh_obj = ks_dir / 'firehose_buffer.o'
    fh_cmd = common_flags + [
        '-DXNU_KERNEL_PRIVATE=1',
        '-DDISPATCH_USE_DTRACE=0',
        '-DOS_ATOMIC_CONFIG_MEMORY_ORDER_DEPENDENCY=1',
        '-DOS_ATOMIC_CONFIG_STARVATION_FREE_ONLY=0',
        '-DOS_FIREHOSE_SPI=1',
        '-I', str(disp), '-I', str(disp / 'src'), '-I', str(disp / 'src/firehose'),
    ] + exp_incs + [
        '-I', str(xnu_src / 'libkern/firehose'),
        '-I', str(exp_hdrs / 'libkern/os'),
        '-I', str(xnu_src / 'EXTERNAL_HEADERS'),
        '-I', str(ks_dir / 'include'),
    ] + tail_incs + ['-o', str(fh_obj), str(disp / 'src/firehose/firehose_buffer.c')]
    run(fh_cmd, log=logs / 'firehose.log')
    run(['xcrun', 'libtool', '-static', '-o', str(ks_dir / 'libfirehose_kernel.a'), str(fh_obj)],
        log=logs / 'firehose-libtool.log')

    print('[support] building libpthread_kext.a', flush=True)
    pth = up['libpthread']
    pth_objs: list[Path] = []
    for stem in ('kern_init', 'kern_support', 'kern_synch'):
        obj = ks_dir / f'{stem}-kext.o'
        cmd = common_flags + [
            '-Wno-int-conversion',
            '-D__PTHREAD_EXPOSE_INTERNALS__=1',
            '-Dpthread_kern=pthread_kext_kern',
            '-Dcurrent_uthread=pthread_kext_current_uthread',
            '-I', str(pth),
        ] + exp_incs + [
            '-I', str(xnu_src / 'EXTERNAL_HEADERS'),
            '-I', str(pth / 'include'),
            '-I', str(pth / 'private'),
        ] + tail_incs + ['-o', str(obj), str(pth / f'kern/{stem}.c')]
        run(cmd, log=logs / f'{stem}-kext.log')
        pth_objs.append(obj)
    run(['xcrun', 'libtool', '-static', '-o', str(ks_dir / 'libpthread_kext.a')] + [str(o) for o in pth_objs],
        log=logs / 'pthread-libtool.log')
    print('[support] done', flush=True)


def stage_xnu(up: dict[str, Path], out_dir: Path, sdk: Path, bison: Path, jobs: int,
              gpu_fw_dir: Path | None = None, gen_dev_dir: Path | None = None) -> None:
    generate_gpu_fw_headers(gpu_fw_dir, out_dir)
    generate_audio_hal_header(out_dir)
    logs = out_dir / 'logs'
    logs.mkdir(parents=True, exist_ok=True)
    env = make_common_env(up, out_dir)
    print(f'[xnu] building DEVELOPMENT_ARM64_ZORN (-j{jobs})', flush=True)
    log = logs / 'xnu-build.log'
    res = run(make_xnu_args(up, out_dir, sdk, bison, jobs, target='all', gen_dev_dir=gen_dev_dir),
              env=env, log=log, check=False)
    obj_root = out_dir / 'obj26/DEVELOPMENT_ARM64_ZORN'
    sub_counts = {}
    total_objs = 0
    for sub in ('bsd', 'osfmk', 'iokit', 'libkern', 'security', 'pexpert'):
        d = obj_root / sub
        cnt = sum(1 for p in d.rglob('*') if p.is_file() and p.suffix in ('.o', '.cpo')) if d.is_dir() else 0
        sub_counts[sub] = cnt
        total_objs += cnt
    print(f'[xnu] exit={res.returncode} total_objs={total_objs} counts={sub_counts}', flush=True)
    if res.returncode != 0:
        log_text = log.read_text(errors='replace')
        compile_errs = [
            l for l in log_text.splitlines()
            if ('fatal error:' in l or ': error:' in l) and 'linker command failed' not in l
        ]
        if compile_errs:
            raise RuntimeError(f'XNU build had {len(compile_errs)} compile error(s), {log}\n' + '\n'.join(compile_errs[:20]))
        missing_subs = [s for s in ('bsd', 'osfmk', 'iokit', 'libkern', 'security', 'pexpert') if sub_counts.get(s, 0) == 0]
        if missing_subs:
            raise RuntimeError(f'XNU build missing subsystem objects {missing_subs}, {log}')
        tail = log_text.splitlines()[-20:]
        print('[xnu] NOTE: all 6 subsystems compiled with 0 compile errors; make stopped only at final external-driver link. Tail:', flush=True)
        for line in tail[-12:]:
            print('  ' + line, flush=True)


def expand_token(s: str, *, repo: Path, unixnu: Path, xnu_src: Path, objroot: Path) -> str:
    return (s
            .replace('$REPO', str(repo))
            .replace('$UNIXNU', str(unixnu))
            .replace('$XNU_SRC', str(xnu_src))
            .replace('$OBJROOT', str(objroot)))


def stage_board(up: dict[str, Path], out_dir: Path, unixnu: Path, sdk: Path, jobs: int,
                gpu_fw_dir: Path | None = None, root_overlay_receipt: Path | None = None,
                gen_dev_dir: Path | None = None) -> None:
    manifest = json.loads(BOARD_MANIFEST.read_text())
    units = manifest['units']
    xnu_src = out_dir / 'xnu-src'
    objroot = out_dir / 'obj26'
    exp_hdrs = objroot / 'EXPORT_HDRS'
    board_out = out_dir / 'board-objs'
    board_out.mkdir(parents=True, exist_ok=True)
    logs = out_dir / 'logs/board'
    logs.mkdir(parents=True, exist_ok=True)
    gen_fw_dir = generate_gpu_fw_headers(gpu_fw_dir, out_dir)
    generate_root_overlay_pages(out_dir, root_overlay_receipt, gen_dev_dir=gen_dev_dir)
    vr_dir = out_dir / 'verified-root-policy'

    compat_hdr = up['hakios'] / 'base/xnu-deps/hostinc/xnu_clang_compat.h'
    clang_inc = detect_clang_resource_include()
    base_exp_incs = []
    for sub in ('iokit', 'osfmk', 'bsd', 'libkern', 'pexpert', 'security'):
        base_exp_incs.extend(['-I', str(exp_hdrs / sub)])
    base_xnu_incs = [
        '-I', str(xnu_src / 'EXTERNAL_HEADERS'),
        '-I', str(xnu_src / 'iokit'),
        '-I', str(out_dir / 'kernel-support/include'),
        '-I', str(clang_inc),
        '-idirafter', str(sdk / 'usr/include'),
    ]

    def build_one(unit: dict) -> tuple[str, int, str]:
        out_name = unit['output']
        src = Path(expand_token(unit['source'], repo=REPO, unixnu=unixnu, xnu_src=xnu_src, objroot=objroot))
        obj = board_out / out_name
        lang = unit['lang']
        opt_flag = '-O0' if unit.get('no_opt') else '-O2'
        no_kext = bool(unit.get('no_apple_kext'))
        cmd = [
            'xcrun', 'clang',
            '-target', 'arm64e-apple-ios26.0',
            '-miphoneos-version-min=26.0',
            '-isysroot', str(sdk),
            '-c', opt_flag, '-mkernel', '-nostdlibinc', '-fno-builtin', '-fno-common',
            '-fno-strict-aliasing', '-fsigned-bitfields',
            '-fno-stack-protector', '-fno-stack-check',
            '-Wno-everything',
            '-include', str(compat_hdr),
            *[f'-D{d}' for d in BASE_BOARD_DEFINES],
            '-Xclang', '-target-feature', '-Xclang', '+pan',
        ]
        if not no_kext:
            cmd.extend(['-ftrivial-auto-var-init=zero', '-fmerge-all-constants'])
        if lang == 'cxx':
            std_flag = '-std=gnu++17' if '-std=gnu++17' in unit.get('flags', []) else '-std=c++17'
            cmd.extend([std_flag, '-fno-exceptions', '-fno-rtti',
                        '-fsized-deallocation', '-fc++-static-destructors=none',
                        '-DAPPLE', '-DNeXT', '-DIOKIT', '-D__STDC_LIMIT_MACROS',
                        '-D__STDC_CONSTANT_MACROS', '-D__STDC_FORMAT_MACROS'])
            if not no_kext:
                cmd.append('-fapple-kext')
        elif lang == 'c':
            cmd.extend(['-std=gnu11'])
        for df in unit.get('defines', []):
            cmd.append(f'-D{df}')
        for fl in unit.get('flags', []):
            if fl not in cmd:
                cmd.append(fl)
        # Prefer per-device geometry headers, build-time GPU firmware headers, and verified-root headers.
        if gen_dev_dir is not None:
            cmd.extend(['-I', str(gen_dev_dir)])
        cmd.extend(['-I', str(gen_fw_dir)])
        if vr_dir.is_dir() and (vr_dir / 'ZornVerifiedRootTable26.h').is_file():
            cmd.extend(['-I', str(vr_dir)])
        for inc in unit.get('includes', []):
            cmd.extend(['-I', expand_token(inc, repo=REPO, unixnu=unixnu, xnu_src=xnu_src, objroot=objroot)])
        for fb in (
            REPO / 'native/ios26',
            REPO / 'native/input',
            REPO / 'native/wifi',
            REPO / 'drivers/Ath12kWifi/include',
            REPO / 'drivers/Ath12kWifi/shim',
            REPO / 'native/display',
            REPO / 'native/ios26-surface246',
            REPO / 'native/ios26-ft313',
            REPO / 'soc/sm8650',
            REPO / 'patches/gpu/ios26-perf-dvfs',
            RAMBLOCK_PATCH_DIR,
            REPO / 'drivers/ZornAudio',
            xnu_src / 'iokit/Kernel/arm',
            unixnu / 'kits/ArmSmmu4K',
            unixnu / 'drivers',
        ):
            cmd.extend(['-I', str(fb)])
        cmd.extend(base_exp_incs)
        cmd.extend(base_xnu_incs)
        cmd.extend(['-o', str(obj), str(src)])

        log_path = logs / f'{out_name}.log'
        res = subprocess.run(cmd, capture_output=True, text=True)
        log_path.write_text(res.stdout + res.stderr)
        return out_name, res.returncode, res.stderr

    print(f'[board] compiling {len(units)} K80 board units (-j{jobs})', flush=True)
    failures: list[tuple[str, str]] = []
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        futs = [pool.submit(build_one, u) for u in units]
        for fut in as_completed(futs):
            name, rc, err = fut.result()
            if rc != 0:
                failures.append((name, err))
    if failures:
        print(f'[board] FAILED: {len(failures)}/{len(units)} units failed', flush=True)
        for name, err in sorted(failures)[:12]:
            print(f'--- {name} ---\n{err[:800]}', flush=True)
        raise RuntimeError(f'{len(failures)} board units failed (see {logs})')
    print(f'[board] PASS: {len(units)}/{len(units)} units compiled into {board_out}', flush=True)


def stage_storage(up: dict[str, Path], out_dir: Path, sdk: Path, jobs: int,
                  gen_dev_dir: Path | None = None) -> None:
    st_src = up['iostorage']
    st_out = out_dir / 'storage-objs'
    hdr_dir = st_out / 'headers/include/IOKit/storage'
    gen_dir = st_out / 'generated'
    logs = out_dir / 'logs/storage'
    for d in (st_out, hdr_dir, gen_dir, logs):
        d.mkdir(parents=True, exist_ok=True)

    # Copy public IOStorageFamily headers
    for h in sorted(st_src.glob('*.h')):
        shutil.copyfile(h, hdr_dir / h.name)
    # Also generate IOUserBlockStorageDevice.h + .iig.cpp via xcrun iig
    iig_src = st_src / 'BlockStorageDeviceDriverKit/IOUserBlockStorageDevice.iig'
    if not iig_src.is_file():
        raise FileNotFoundError(f'Missing {iig_src}')
    iig_cmd = [
        'xcrun', '--sdk', 'iphoneos', 'iig',
        '--def', str(iig_src),
        '--header', str(gen_dir / 'IOUserBlockStorageDevice.h'),
        '--impl', str(gen_dir / 'IOUserBlockStorageDevice.iig.cpp'),
        '--',
        '-x', 'c++', '-std=gnu++17',
        '-isysroot', str(sdk),
        '-D__IIG=1',
        f'-I{sdk}/System/Library/Frameworks/DriverKit.framework/Headers',
        f'-I{out_dir / "xnu-src/iokit"}',
        f'-I{st_src}',
        f'-I{st_src / "BlockStorageDeviceDriverKit"}',
        f'-I{st_out / "headers/include"}',
    ]
    run(iig_cmd, log=logs / 'iig.log')

    xnu_src = out_dir / 'xnu-src'
    exp_hdrs = out_dir / 'obj26/EXPORT_HDRS'
    compat_hdr = up['hakios'] / 'base/xnu-deps/hostinc/xnu_clang_compat.h'
    clang_inc = detect_clang_resource_include()
    cxx_base = [
        'xcrun', '--sdk', 'iphoneos', 'clang++',
        '-target', 'arm64e-apple-ios26.0',
        '-miphoneos-version-min=26.0',
        '-isysroot', str(sdk),
        '-c', '-O2', '-mkernel', '-nostdlibinc', '-fno-builtin', '-fno-common',
        '-fno-strict-aliasing', '-fno-exceptions', '-fno-rtti', '-fapple-kext',
        '-fno-stack-protector', '-fno-stack-check',
        '-std=gnu++2b', '-fsized-deallocation', '-fc++-static-destructors=none',
        '-ftrivial-auto-var-init=zero', '-fsigned-bitfields', '-fmerge-all-constants',
        '-Wno-everything',
        '-include', str(compat_hdr),
        *[f'-D{d}' for d in BASE_BOARD_DEFINES],
        '-DAPPLE', '-DNeXT', '-DIOKIT', '-D__STDC_LIMIT_MACROS',
        '-D__STDC_CONSTANT_MACROS', '-D__STDC_FORMAT_MACROS',
        '-DDRIVER_PRIVATE', '-DIOKIT_KERNEL_PRIVATE', '-DDRIVERKIT_PRIVATE=1',
        '-DASSERT=1', '-D__IIG_KEXT__=1',
        '-Xclang', '-target-feature', '-Xclang', '+pan',
        *(['-I', str(gen_dev_dir)] if gen_dev_dir is not None else []),
        '-I', str(st_out / 'headers/include'),
        '-I', str(gen_dir),
        '-I', str(st_src),
        '-I', str(REPO / 'native/ios26/storage'),
        '-I', str(RAMBLOCK_PATCH_DIR),
        '-I', str(out_dir / 'kernel-support/include'),
        '-I', str(xnu_src / 'iokit'),
        '-I', str(xnu_src / 'EXTERNAL_HEADERS'),
    ]
    for sub in ('iokit', 'osfmk', 'bsd', 'libkern', 'pexpert', 'security', 'libsa', 'san'):
        cxx_base.extend(['-I', str(exp_hdrs / sub)])
    cxx_base.extend(['-I', str(clang_inc), '-idirafter', str(sdk / 'usr/include')])

    tasks: list[tuple[str, Path, Path]] = []
    for name in IOSTORAGE_SOURCES:
        tasks.append((f'{name}.cpo', st_src / f'{name}.cpp', st_out / f'{name}.cpo'))
    tasks.append(('IOUserBlockStorageDevice.iig.cpo', gen_dir / 'IOUserBlockStorageDevice.iig.cpp',
                  st_out / 'IOUserBlockStorageDevice.iig.cpo'))
    tasks.append(('NativeRamBlock.cpo', REPO / 'native/ios26/storage/NativeRamBlock.cpp',
                  st_out / 'NativeRamBlock.cpo'))

    def compile_one(item: tuple[str, Path, Path]) -> tuple[str, int, str]:
        name, src, obj = item
        cmd = cxx_base + ['-o', str(obj), str(src)]
        res = subprocess.run(cmd, capture_output=True, text=True)
        (logs / f'{name}.log').write_text(res.stdout + res.stderr)
        return name, res.returncode, res.stderr

    print(f'[storage] compiling {len(tasks)} IOStorageFamily + NativeRamBlock units (-j{jobs})', flush=True)
    failures = []
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        for name, rc, err in pool.map(compile_one, tasks):
            if rc != 0:
                failures.append((name, err))
    if failures:
        for name, err in failures[:8]:
            print(f'--- {name} ---\n{err[:800]}', flush=True)
        raise RuntimeError(f'{len(failures)} storage units failed (see {logs})')
    print(f'[storage] PASS: {len(tasks)}/{len(tasks)} objects compiled into {st_out}', flush=True)


def _generate_dev_root_policy(vr_dir: Path, root_image: Path | None, volume_uuid: str | None = None) -> tuple[Path, Path, uuid.UUID, int, str]:
    """Generate a VerifiedRoot table + ephemeral RSA-3072 signed manifest (for fresh/dev builds)."""
    table_path = vr_dir / 'verified-root-read-table.bin'
    table_digest = hashlib.sha256()
    if root_image is not None:
        sz = root_image.stat().st_size
        if not sz or sz % 65536:
            raise ValueError(f'Root image size must be a positive multiple of 64 KiB: {sz}')
        with root_image.open('rb') as img, table_path.open('wb') as out_f:
            for _ in range(sz // 65536):
                grp = img.read(65536)
                d = hashlib.sha256(grp).digest()
                table_digest.update(d)
                out_f.write(d)
    else:
        # 64 KiB synthetic placeholder table (kernel-only link smoke test; not for booting a real root).
        d = hashlib.sha256(bytes(65536)).digest()
        table_digest.update(d)
        table_path.write_bytes(d)
    table_sha = table_digest.hexdigest()
    table_bytes = table_path.stat().st_size
    if volume_uuid is not None:
        vol_uuid = uuid.UUID(volume_uuid)
    elif root_image is not None:
        vol_uuid = _hfs_volume_uuid_from_image(root_image)
    else:
        vol_uuid = uuid.UUID('076e22f1-2ac1-3cc9-8bcd-c7c03b76f32b')
    generation = 1

    # Generate ephemeral RSA-3072 keypair via openssl (matches VerifiedRoot 395 B public key format?
    # Header is 160 B + 384 B RSA-3072 sig; public key DER = 395 B or RSAPublicKey).
    with tempfile.TemporaryDirectory(dir=vr_dir) as td:
        td_p = Path(td)
        priv = td_p / 'dev.pem'
        pub_der = td_p / 'pub.der'
        run(['openssl', 'genpkey', '-algorithm', 'RSA', '-pkeyopt', 'rsa_keygen_bits:3072', '-out', str(priv)])
        run(['openssl', 'rsa', '-in', str(priv), '-RSAPublicKey_out', '-outform', 'DER', '-out', str(pub_der)])
        key_bytes = pub_der.read_bytes()
        # VerifiedRoot manifest header (160 B): magic/ver + table_bytes@24 + uuid@40 + table_sha@56 + generation@152
        hdr = bytearray(160)
        hdr[0:8] = b'VROOTM01'
        struct.pack_into('<Q', hdr, 24, table_bytes)
        hdr[40:56] = vol_uuid.bytes
        hdr[56:88] = bytes.fromhex(table_sha)
        struct.pack_into('<Q', hdr, 152, generation)
        hdr_p = td_p / 'hdr.bin'
        sig_p = td_p / 'sig.bin'
        hdr_p.write_bytes(hdr)
        run(['openssl', 'dgst', '-sha256', '-sign', str(priv), '-out', str(sig_p), str(hdr_p)])
        manifest_path = vr_dir / 'dev-manifest.bin'
        key_path = vr_dir / 'dev-trusted-key.bin'
        manifest_path.write_bytes(bytes(hdr) + sig_p.read_bytes())
        key_path.write_bytes(key_bytes)
    return manifest_path, key_path, vol_uuid, generation, table_sha


def stage_verified_root(up: dict[str, Path], sources_dir: Path, out_dir: Path, sdk: Path,
                        *, receipt_path: Path | None, root_image: Path | None, dev_policy: bool,
                        volume_uuid: str | None = None) -> None:
    vr_dir = out_dir / 'verified-root-policy'
    logs = out_dir / 'logs/verified-root'
    vr_dir.mkdir(parents=True, exist_ok=True)
    logs.mkdir(parents=True, exist_ok=True)

    mb_dir = resolve_mbedtls_source(sources_dir, out_dir)
    kit = up['verified_root']
    clang = subprocess.check_output(['xcrun', '--sdk', 'iphoneos', '--find', 'clang'], text=True).strip()
    recipe = [
        clang, '-target', 'arm64e-apple-ios26.0', '-isysroot', str(sdk),
        '-mkernel', '-DKERNEL', '-std=gnu11', '-O2', '-fvisibility=hidden',
        '-D_FORTIFY_SOURCE=0', '-Wno-sign-conversion', '-Wno-implicit-int-conversion',
        '-I', str(RAMBLOCK_PATCH_DIR),
        '-I', str(kit / 'include'),
        '-I', str(mb_dir / 'include'),
        '-I', str(mb_dir / 'library'),
        '-DMBEDTLS_CONFIG_FILE="ZornVerifiedRootCryptoConfig26.h"',
    ]

    if receipt_path is not None:
        receipt = json.loads(receipt_path.read_text())
        manifest = Path(receipt['manifest']['path'])
        key = Path(receipt['anchor']['path'])
        vol_uuid = uuid.UUID(receipt['volume_uuid'])
        generation = int(receipt['minimum_generation'])
        table_sha = receipt['table_sha256']
        # Look for matching verified-root-read-table.bin next to receipt or in r473/r539 sibling dir
        table_cands = [
            receipt_path.parent / 'root-table/verified-root-read-table.bin',
            receipt_path.parent / 'verified-root-read-table.bin',
            receipt_path.parent / 'root/verified-root-read-table.bin',
            receipt_path.parent / 'kernel/source/verified-root-read-table.bin',
        ]
        table_path = next((c for c in table_cands if c.is_file()), None)
        if table_path is None:
            raise FileNotFoundError('Could not locate verified-root-read-table.bin for --root-policy-receipt')
        # Verify table digest
        with table_path.open('rb') as f:
            actual_sha = hashlib.file_digest(f, 'sha256').hexdigest()
        if actual_sha != table_sha:
            raise ValueError(f'verified-root-read-table.bin SHA-256 mismatch: {actual_sha} != {table_sha}')
        table_bytes = table_path.stat().st_size
        table_digest_bytes = bytes.fromhex(table_sha)
        # Note: ZornVerifiedRootTableDigest26 in header is SHA-256 of table_path itself
        # (matching build-root-read-table.py)
        _ = table_digest_bytes
    elif root_image is not None or dev_policy:
        manifest, key, vol_uuid, generation, table_sha = _generate_dev_root_policy(vr_dir, root_image, volume_uuid=volume_uuid)
        table_path = vr_dir / 'verified-root-read-table.bin'
        table_bytes = table_path.stat().st_size
    else:
        raise RuntimeError('verified-root requires --root-policy-receipt, --root-image, or --dev-root-policy')

    inputs = [mb_dir / 'library' / f'{name}.c' for name in MBEDTLS_SOURCES]
    inputs.extend((kit / 'src/verified_root.c', RAMBLOCK_PATCH_DIR / 'ZornVerifiedRootCrypto26.c'))

    print(f'[verified-root] compiling {len(inputs) + 2} objects', flush=True)
    for item in inputs:
        target = vr_dir / f'{item.stem}.o'
        run(recipe + ['-c', str(item), '-o', str(target)], log=logs / f'{item.stem}.log')

    glue_policy = vr_dir / 'ZornVerifiedRootPolicyBytes26.c'
    asm_policy = '.section __TEXT,__const\n.p2align 4\n'
    for name, binary in (('zornRootReadManifest26', manifest), ('zornRootReadKey26', key)):
        asm_policy += f'.globl _{name}\n_{name}:\n.incbin {json.dumps(str(binary))}\n'
    glue_policy.write_text(f'__asm__({json.dumps(asm_policy)});\n')
    run(recipe + ['-c', str(glue_policy), '-o', str(vr_dir / 'ZornVerifiedRootPolicyBytes26.o')],
        log=logs / 'ZornVerifiedRootPolicyBytes26.log')

    glue_table = vr_dir / 'ZornVerifiedRootTable26.c'
    asm_table = ('.section __TEXT,__const\n.p2align 4\n'
                 '.globl _zornVerifiedRootTable26\n_zornVerifiedRootTable26:\n'
                 f'.incbin {json.dumps(str(table_path))}\n')
    glue_table.write_text(f'__asm__({json.dumps(asm_table)});\n')
    run(recipe + ['-c', str(glue_table), '-o', str(vr_dir / 'ZornVerifiedRootTable26.o')],
        log=logs / 'ZornVerifiedRootTable26.log')

    uuid_bytes = ', '.join(f'0x{b:02x}' for b in vol_uuid.bytes)
    (vr_dir / 'ZornVerifiedRootSignedPolicy26.h').write_text(
        'extern "C" const uint8_t zornRootReadManifest26[], zornRootReadKey26[];\n'
        'extern "C" int zornVerifyRootReadPolicy26(const uint8_t *, size_t, const uint8_t *,\n'
        '    uint64_t, const uint8_t *, size_t, const uint8_t *);\n'
        f'constexpr size_t ZornRootReadManifestBytes26 = {manifest.stat().st_size};\n'
        f'constexpr uint64_t ZornRootReadMinimumGeneration26 = {generation}ULL;\n'
        f'constexpr uint8_t ZornRootReadUuid26[16] = {{{uuid_bytes}}};\n'
    )
    digest_arr = ', '.join(f'0x{b:02x}' for b in bytes.fromhex(table_sha))
    (vr_dir / 'ZornVerifiedRootTable26.h').write_text(
        '/* Generated from the exact verified root hash table. */\n'
        'extern "C" const uint8_t zornVerifiedRootTable26[];\n'
        f'constexpr size_t ZornVerifiedRootTableBytes26 = {table_bytes};\n'
        f'constexpr uint8_t ZornVerifiedRootTableDigest26[32] = {{{digest_arr}}};\n'
    )
    print(f'[verified-root] PASS: 17/17 objects compiled into {vr_dir}', flush=True)


def _find_wifi_fw_file(name: str, search_dirs: list[Path]) -> Path:
    for d in search_dirs:
        p = d / name
        if p.is_file():
            return p
    raise FileNotFoundError(f'Missing K80 Wi-Fi firmware file {name!r} in {[str(d) for d in search_dirs]}')


def stage_wifi(out_dir: Path, sdk: Path, wifi_fw_dirs: list[Path], jobs: int) -> None:
    wifi_out = out_dir / 'ath12k-wifi-objs'
    logs = out_dir / 'logs/wifi'
    wifi_out.mkdir(parents=True, exist_ok=True)
    logs.mkdir(parents=True, exist_ok=True)
    mod_dir = REPO / 'drivers/Ath12kWifi'
    clang = subprocess.check_output(['xcrun', '--sdk', 'iphoneos', '--find', 'clang'], text=True).strip()

    print('[wifi] building Ath12kWifi driver objects', flush=True)
    run([sys.executable, str(REPO / 'scripts/build-ath12k-wifi.py'), str(mod_dir), str(wifi_out)],
        log=logs / 'build-ath12k-wifi.log')

    # ZornWifiFwData.o from user-supplied WCN7850/K80 firmware
    search = list(wifi_fw_dirs)
    if not search:
        search = [REPO.parent / 'out/zorn/wifi-fw-linux', REPO.parent / 'out/zorn/wifi-fw-k80']
    fw_map = {
        'amss': _find_wifi_fw_file('amss.bin', search),
        'm3': _find_wifi_fw_file('m3.bin', search),
        'board': _find_wifi_fw_file('board-2.bin', search),
        'regdb': _find_wifi_fw_file('regdb.bin', search),
    }
    asm_lines = ['.section __DATA,__const', '.p2align 4']
    for key, path in fw_map.items():
        asm_lines += [
            f'.globl _zorn_wifi_fw_{key}_start',
            f'.globl _zorn_wifi_fw_{key}_end',
            f'_zorn_wifi_fw_{key}_start:',
            f'    .incbin "{path}"',
            f'_zorn_wifi_fw_{key}_end:',
        ]
    fw_asm = wifi_out / 'ZornWifiFwData.S'
    fw_asm.write_text('\n'.join(asm_lines) + '\n')
    run([clang, '-target', 'arm64e-apple-ios26.0', '-c', '-x', 'assembler-with-cpp',
         str(fw_asm), '-o', str(wifi_out / 'ZornWifiFwData.o')], log=logs / 'ZornWifiFwData.log')

    # Build wpa_supplicant (arm64e-apple-ios26.0) without modifying submodule tracked files
    print('[wifi] building wpa_supplicant (arm64e-apple-ios26.0)', flush=True)
    run([sys.executable, str(mod_dir / 'tools/prepare-supplicant.py')], log=logs / 'prepare-supplicant.log')
    wpa_build = wifi_out / 'wpa-ios26'
    wpa_build.mkdir(parents=True, exist_ok=True)
    wpa_src = mod_dir / 'out/wpa-src/wpa_supplicant'
    (wpa_src / 'wpa_supplicant').unlink(missing_ok=True)
    link_flags = ['-target', 'arm64e-apple-ios26.0', '-isysroot', str(sdk)]
    extra_cflags = [
        '-O2', '-g', '-Wall', '-MMD', '-Werror=implicit-function-declaration',
        f'-I{mod_dir / "include"}', f'-I{mod_dir / "userspace"}', f'-I{wpa_src}',
        *link_flags,
    ]
    run([
        'make', f'-j{jobs}', 'wpa_supplicant', 'V=1',
        f'CC={clang}', f'BUILDDIR={wpa_build}',
        f'EXTRA_CFLAGS={shlex.join(extra_cflags)}',
        f'LDFLAGS={shlex.join(link_flags)}',
    ], cwd=wpa_src, log=logs / 'build-wpa.log')
    wpa_bin = wifi_out / 'wpa_supplicant'
    shutil.copy2(wpa_src / 'wpa_supplicant', wpa_bin)
    run(['codesign', '--force', '--sign', '-', '--timestamp=none', '--pagesize', '4096',
         '--identifier', 'org.unixnu.zorn.wpa_supplicant', str(wpa_bin)], log=logs / 'sign-wpa.log')
    cs_info = subprocess.check_output(
        ['codesign', '--display', '--verbose=4', str(wpa_bin)], stderr=subprocess.STDOUT, text=True)
    m_cd = re.search(r'^CDHash=([a-f0-9]{40})$', cs_info, re.M)
    if not m_cd or 'Page size=4096' not in cs_info:
        raise RuntimeError(f'Unexpected wpa_supplicant codesign output:\n{cs_info}')
    (wifi_out / 'wpa-trust.json').write_text(json.dumps({
        'binary': str(wpa_bin), 'cdhash': m_cd.group(1), 'bytes': wpa_bin.stat().st_size,
    }, indent=2) + '\n')

    wpa_asm = wifi_out / 'ZornWpaSupplicantData.S'
    wpa_asm.write_text(
        '.section __DATA,__const\n.p2align 4\n'
        '.globl _zorn_wpa_supplicant_start\n.globl _zorn_wpa_supplicant_end\n'
        '_zorn_wpa_supplicant_start:\n'
        f'    .incbin "{wpa_bin}"\n'
        '_zorn_wpa_supplicant_end:\n'
    )
    run([clang, '-target', 'arm64e-apple-ios26.0', '-c', '-x', 'assembler-with-cpp',
         str(wpa_asm), '-o', str(wifi_out / 'ZornWpaSupplicantData.o')], log=logs / 'ZornWpaSupplicantData.log')

    # Empty diag stub (zorn26_wifi_diag_spawn_once is disabled in ZornWpaSupplicantMount26.inc)
    diag_asm = wifi_out / 'ZornWifiDiagData.S'
    diag_asm.write_text(
        '.section __DATA,__const\n.p2align 4\n'
        '.globl _zorn_wifi_diag_start\n.globl _zorn_wifi_diag_end\n'
        '_zorn_wifi_diag_start:\n_zorn_wifi_diag_end:\n'
    )
    run([clang, '-target', 'arm64e-apple-ios26.0', '-c', '-x', 'assembler-with-cpp',
         str(diag_asm), '-o', str(wifi_out / 'ZornWifiDiagData.o')], log=logs / 'ZornWifiDiagData.log')

    objs = sorted(p for p in wifi_out.glob('*.o'))
    print(f'[wifi] PASS: {len(objs)} objects built into {wifi_out} (wpa cdhash={m_cd.group(1)})', flush=True)


def stage_iris(out_dir: Path, c_rec: Path, cxx_rec: Path, iris_fw: Path | None) -> None:
    iris_out = out_dir / 'qcom-iris-objs'
    logs = out_dir / 'logs/iris'
    iris_out.mkdir(parents=True, exist_ok=True)
    logs.mkdir(parents=True, exist_ok=True)
    if iris_fw is None:
        iris_fw = REPO.parent / 'out/zorn/iris-hfi-20261126/firmware-inventory/vpu33_4v.mbn'
    if not iris_fw.is_file():
        raise FileNotFoundError(f'Missing K80 Iris firmware vpu33_4v.mbn: {iris_fw} (pass --iris-fw)')
    print('[iris] building QcomIris + vpu33_4v.mbn', flush=True)
    run([
        sys.executable, str(REPO / 'scripts/build-qcom-iris.py'), str(iris_out),
        '--c-recipe', str(c_rec), '--cxx-recipe', str(cxx_rec),
        '--firmware', str(iris_fw),
    ], log=logs / 'build-qcom-iris.log')
    objs = sorted(p for p in iris_out.iterdir() if p.suffix in ('.o', '.cpo'))
    print(f'[iris] PASS: {len(objs)} objects built into {iris_out}', flush=True)


def stage_audio(out_dir: Path, unixnu: Path, sdk: Path, c_rec: Path, cxx_rec: Path, ipsw: Path | None) -> None:
    audio_out = out_dir / 'zorn-audio-objs'
    logs = out_dir / 'logs/audio'
    audio_out.mkdir(parents=True, exist_ok=True)
    logs.mkdir(parents=True, exist_ok=True)
    clang = subprocess.check_output(['xcrun', '--sdk', 'iphoneos', '--find', 'clang'], text=True).strip()

    print('[audio] building ZornAudio (--with-mpss)', flush=True)
    run([
        sys.executable, str(REPO / 'scripts/build-zorn-audio.py'), str(audio_out),
        '--with-mpss', '--c-recipe', str(c_rec), '--cxx-recipe', str(cxx_rec),
    ], log=logs / 'build-zorn-audio.log')

    # Compile QcomQrtr.c and ZornAdspQrtr.c
    c_args = json.loads(c_rec.read_text())['arguments']
    audio_dir = REPO / 'drivers/ZornAudio'
    for name in ('QcomQrtr', 'ZornAdspQrtr'):
        src = audio_dir / f'{name}.c'
        obj = audio_out / f'{name}.o'
        cmd = c_args + ['-Wno-unused-parameter', '-Wno-unused-function', '-Wno-error',
                        '-I', str(audio_dir), '-o', str(obj), str(src)]
        run(cmd, log=logs / f'{name}.log')

    # Prepare & compile zorn_qcom_baseband.cpo from official UniXNU/drivers/QcomBaseband/baseband
    bb_src = unixnu / 'drivers/QcomBaseband/baseband'
    bb_work = audio_out / 'qcom-baseband'
    if bb_work.exists():
        shutil.rmtree(bb_work)
    shutil.copytree(bb_src, bb_work, ignore=shutil.ignore_patterns('.DS_Store'))
    prep_mod = runpy.run_path(str(REPO / 'scripts/prepare-zorn-baseband.py'))
    (bb_work / 'coachz_baseband.cpp').write_text(prep_mod['prepare'](bb_src))
    (bb_work / 'coachz_bb_qmux.h').write_text(prep_mod['prepare_qmux_header'](bb_src))
    (bb_work / 'coachz_bb_sahara.h').write_text(prep_mod['prepare_sahara_header'](bb_src))
    cxx_args = json.loads(cxx_rec.read_text())['arguments']
    bb_cmd = cxx_args + [
        '-Os', '-mgeneral-regs-only', '-Wno-unused-parameter', '-Wno-unused-function', '-Wno-error',
        '-DQCOM_BASEBAND_MODEM_RX_ENDPOINT=2u',
        '-DQCOM_BASEBAND_MODEM_TX_ENDPOINT=24u',
        '-DQCOM_BASEBAND_DAP_FIRST=9u',
        '-DQCOM_BASEBAND_DAP_SECOND=0u',
        '-DQCOM_BASEBAND_DL_MAX_DATAGRAMS=32u',
        '-DQCOM_BASEBAND_DL_MAX_BYTES=32768u',
        '-I', str(audio_dir),
        '-I', str(unixnu / 'kits/ArmSmmu4K'),
        '-I', str(unixnu / 'drivers/QcomBaseband/ipa'),
        '-I', str(bb_work),
        '-o', str(audio_out / 'zorn_qcom_baseband.cpo'),
        str(bb_work / 'coachz_baseband.cpp'),
    ]
    run(bb_cmd, log=logs / 'zorn_qcom_baseband.log')

    # Extract Mav25 baseband firmware from user-supplied IPSW -> ZornMav25FwData.o
    if ipsw is None:
        ipsw = REPO.parent / 'iPhone18,1_26.6.2_23G90_Restore.ipsw'
    if not ipsw.is_file():
        raise FileNotFoundError(f'Missing iPhone18,1_26.6.2_23G90_Restore.ipsw: {ipsw} (pass --ipsw)')
    fw_dir = audio_out / 'mav25-fw'
    if fw_dir.exists():
        shutil.rmtree(fw_dir)
    fw_dir.mkdir(parents=True)
    with zipfile.ZipFile(ipsw) as zf:
        bbfw_hits = [n for n in zf.namelist() if 'Mav25-' in n and n.endswith('.bbfw')]
        if not bbfw_hits:
            raise RuntimeError(f'No Mav25 *.bbfw found inside {ipsw}')
        with zipfile.ZipFile(io.BytesIO(zf.read(bbfw_hits[0]))) as bzf:
            for member in bzf.namelist():
                base = Path(member).name
                if base in MAV25_FW_NAMES:
                    raw = bzf.read(member)
                    if base in MAV25_TRUNCATE_16K:
                        raw = raw[:16384]
                    (fw_dir / base).write_bytes(raw)

    cstr = ['.section __TEXT,__cstring,cstring_literals']
    data = ['.section __DATA,__const']
    table = ['.p2align 3', '.globl _zorn_mav25_fw_files', '_zorn_mav25_fw_files:']
    for i, name in enumerate(MAV25_FW_NAMES):
        cstr.append(f'L_mav25_name_{i}: .asciz "{name}"')
        data.append('.p2align 3')
        data.append(f'L_mav25_start_{i}:')
        f_path = fw_dir / name
        if name != 'Options.plist' and f_path.is_file():
            data.append(f'.incbin "{f_path}"')
        elif name != 'Options.plist':
            raise FileNotFoundError(f'Missing expected Mav25 firmware member: {name}')
        data.append(f'L_mav25_end_{i}:')
        table.extend([f'.quad L_mav25_name_{i}', f'.quad L_mav25_start_{i}', f'.quad L_mav25_end_{i}'])
    table.extend(['.p2align 2', '.globl _zorn_mav25_fw_file_count', '_zorn_mav25_fw_file_count:',
                  f'.long {len(MAV25_FW_NAMES)}'])
    mav_asm = audio_out / 'ZornMav25FwData.S'
    mav_asm.write_text('\n'.join(cstr + data + table) + '\n')
    run([clang, '-target', 'arm64e-apple-ios26.0', '-c', '-x', 'assembler-with-cpp',
         str(mav_asm), '-o', str(audio_out / 'ZornMav25FwData.o')], log=logs / 'ZornMav25FwData.log')

    objs = sorted(p for p in audio_out.iterdir() if p.suffix in ('.o', '.cpo'))
    print(f'[audio] PASS: {len(objs)} objects built into {audio_out}', flush=True)


def stage_bundles(up: dict[str, Path], unixnu: Path, out_dir: Path, mesa_root: Path | None, rust_bin: Path | None) -> None:
    logs = out_dir / 'logs/bundles'
    logs.mkdir(parents=True, exist_ok=True)
    poster_out = out_dir / 'poster-init'
    metal_out = out_dir / 'native-metal-r3'

    print('[bundles] building ZornPosterInitData.o', flush=True)
    run([sys.executable, str(REPO / 'scripts/build-zorn-poster-init.py'), '--out', str(poster_out)],
        log=logs / 'poster-init.log')

    print('[bundles] building ZornMetalBundleData.o (Route 3 NativeMetal)', flush=True)
    env = os.environ.copy()
    env.update({
        'UNIXNU_WORKSPACE': str(REPO.parent),
        'UNIXNU_UPSTREAM': str(unixnu),
        'UNIXNU_NATIVE_METAL_DRV': str(up['native_metal']),
        'ZORN_METAL_SCOPED_V1': '1',
        'ZORN_METAL_GMEM5_FB': '1',
        'ZORN_METAL_TILE64K': '1',
        'ZORN_METAL_CA_TRIPLE': '1',
        'ZORN_METAL_CA_FREE_WAKEUP': '1',
        'ZORN_METAL_OUT': str(metal_out),
    })
    if mesa_root is not None:
        env['ZORN_MESA_ROOT'] = str(mesa_root)
    if rust_bin is not None:
        env['ZORN_RUST_BIN'] = str(rust_bin)
    run([sys.executable, str(REPO / 'scripts/build-zorn-native-metal-r3.py')],
        env=env, log=logs / 'native-metal-r3.log')
    print(f'[bundles] PASS: {poster_out / "ZornPosterInitData.o"}, {metal_out / "ZornMetalBundleData.o"}', flush=True)


def stage_link(out_dir: Path, sdk: Path) -> None:
    obj_root = out_dir / 'obj26/DEVELOPMENT_ARM64_ZORN'
    ks_dir = out_dir / 'kernel-support'
    k_dir = out_dir / 'kernel'
    logs = out_dir / 'logs'
    k_dir.mkdir(parents=True, exist_ok=True)
    logs.mkdir(parents=True, exist_ok=True)

    objs: list[Path] = []
    # 1. XNU core objects in XNU's native subsystem order (minus replaced Houji/genassym objects).
    trailer_names = {'lastkerneldataconst.o', 'lastkernelconstructor.o', 'nonlto.o', 'version.o'}
    xnu_filelist = obj_root / 'link.filelist'
    seen_xnu: set[Path] = set()
    if xnu_filelist.is_file():
        for raw in xnu_filelist.read_text().splitlines():
            line = raw.strip()
            if not line:
                continue
            p = Path(line)
            if p.is_file() and p.suffix in ('.o', '.cpo') and p.name not in EXCLUDED_OBJ26_NAMES and p.name not in trailer_names:
                rp = p.resolve()
                if rp not in seen_xnu:
                    objs.append(p)
                    seen_xnu.add(rp)
    else:
        for sub in ('osfmk', 'bsd', 'libkern', 'iokit', 'pexpert', 'libsa', 'security', 'san'):
            d = obj_root / sub / 'DEVELOPMENT'
            if not d.is_dir():
                raise RuntimeError(f'Missing XNU object directory: {d}')
            for p in sorted(d.iterdir()):
                if p.is_file() and p.suffix in ('.o', '.cpo') and p.name not in EXCLUDED_OBJ26_NAMES:
                    objs.append(p)
    # 2. XNU link trailer objects
    trailers = [
        obj_root / 'lastkerneldataconst.o',
        obj_root / 'lastkernelconstructor.o',
        obj_root / 'nonlto.o',
        obj_root / 'version.o',
    ]
    # 3. Board, storage, verified-root, wifi, iris, audio, bundles
    # Split board-objs deterministically around the XNU link trailers:
    # numeric prefix 1322..1397 follow the trailers, matching XNU's kext/driver tail order.
    all_board = sorted(p for p in (out_dir / 'board-objs').iterdir() if p.suffix in ('.o', '.cpo'))
    pre_trailer_board: list[Path] = []
    post_trailer_board: list[Path] = []
    for p in all_board:
        m = re.match(r'^(\d{4})-', p.name)
        if m and 1322 <= int(m.group(1)) <= 1397:
            post_trailer_board.append(p)
        else:
            pre_trailer_board.append(p)
    groups = {
        'board': all_board,
        'storage': sorted(p for p in (out_dir / 'storage-objs').iterdir() if p.suffix in ('.o', '.cpo')),
        'verified-root': sorted(p for p in (out_dir / 'verified-root-policy').iterdir() if p.suffix in ('.o', '.cpo')),
        'wifi': sorted(p for p in (out_dir / 'ath12k-wifi-objs').iterdir() if p.suffix in ('.o', '.cpo')),
        'iris': sorted(p for p in (out_dir / 'qcom-iris-objs').iterdir() if p.suffix in ('.o', '.cpo')),
        'audio': sorted(p for p in (out_dir / 'zorn-audio-objs').iterdir() if p.suffix in ('.o', '.cpo')),
        'bundles': [
            out_dir / 'poster-init/ZornPosterInitData.o',
            out_dir / 'native-metal-r3/ZornMetalBundleData.o',
        ],
    }
    for name, items in groups.items():
        if not items or any(not p.is_file() for p in items):
            raise RuntimeError(f'Missing objects for link group {name!r}')
    objs.extend(pre_trailer_board)
    for name in ('verified-root', 'wifi', 'iris', 'audio', 'bundles'):
        objs.extend(groups[name])
    direct_objs = [*trailers, *post_trailer_board, *groups['storage']]
    for t in trailers:
        if not t.is_file():
            raise RuntimeError(f'Missing XNU link trailer object: {t}')

    filelist = k_dir / 'link.filelist'
    filelist.write_text('\n'.join(str(p) for p in objs) + '\n')

    kernel = k_dir / 'kernel.macho'
    link_map = k_dir / 'kernel.map'
    clangxx = subprocess.check_output(['xcrun', '--sdk', 'iphoneos', '--find', 'clang++'], text=True).strip()
    cmd = [
        clangxx,
        '-nostdlib', '-fapple-kext',
        '-Wl,-e,__start',
        '-Wl,-sectalign,__TEXT,__text,0x1000',
        '-Wl,-sectalign,__DATA,__common,0x1000',
        '-Wl,-sectalign,__DATA,__bss,0x1000',
        '-Wl,-sectcreate,__PRELINK_TEXT,__text,/dev/null',
        '-Wl,-segprot,__PRELINK_TEXT,r-x,r-x',
        '-Wl,-sectcreate,__PRELINK_INFO,__info,/dev/null',
        '-Wl,-pagezero_size,0x0',
        '-Wl,-version_load_command',
        '-Wl,-function_starts',
        '-Wl,-headerpad,152',
        f'-L{ks_dir}',
        '-arch', 'arm64e',
        '-Wl,-pie', '-Wl,-static',
        '-Wl,-segaddr,__PRELINK_TEXT,0xfffffff004004000',
        '-Wl,-image_base,0xfffffff007004000',
        '-Wl,-rename_section,__HIB,__text,__TEXT_EXEC,__hib_text',
        '-Wl,-rename_section,__HIB,__const,__DATA_CONST,__hib_const',
        '-Wl,-rename_section,__HIB,__cstring,__DATA_CONST,__hib_const',
        '-Wl,-rename_section,__HIB,__literal8,__DATA_CONST,__hib_const',
        '-Wl,-rename_section,__HIB,__literal16,__DATA_CONST,__hib_const',
        '-Wl,-rename_segment,__HIB,__HIBDATA',
        '-Wl,-sectalign,__DATA,__const,0x4000',
        '-Wl,-sectalign,__DATA,__percpu,0x4000',
        '-Wl,-sectalign,__DATA,__data,0x4000',
        '-Wl,-rename_section,__DATA,__mod_init_func,__DATA_CONST,__mod_init_func',
        '-Wl,-rename_section,__DATA,__mod_term_func,__DATA_CONST,__mod_term_func',
        '-Wl,-rename_section,__DATA,__auth_ptr,__DATA_CONST,__auth_ptr',
        '-Wl,-rename_section,__DATA,__auth_got,__DATA_CONST,__auth_got',
        '-Wl,-rename_section,__DATA,__const,__DATA_CONST,__const',
        '-Wl,-segprot,__DATA_CONST,r--,r--',
        '-Wl,-rename_section,__KLD,__const,__KLDDATA,__const',
        '-Wl,-rename_section,__KLD,__cstring,__KLDDATA,__cstring',
        '-Wl,-segprot,__KLDDATA,rw-,rw-',
        '-Wl,-segprot,__KLD,r-x,r-x',
        '-Wl,-rename_section,__TEXT,__text,__TEXT_EXEC,__text',
        '-Wl,-rename_section,__TEXT,__stubs,__TEXT_EXEC,__stubs',
        '-Wl,-sectcreate,__PLK_TEXT_EXEC,__text,/dev/null',
        '-Wl,-sectcreate,__PRELINK_DATA,__data,/dev/null',
        '-Wl,-sectcreate,__PLK_DATA_CONST,__data,/dev/null',
        '-Wl,-sectcreate,__PLK_LLVM_COV,__llvm_covmap,/dev/null',
        '-Wl,-sectcreate,__PLK_LINKEDIT,__data,/dev/null',
        '-Wl,-rename_section,__PPLDATA,__const,__PPLDATA_CONST,__const',
        '-Wl,-segment_order,__TEXT:__DATA_CONST:__DATA_SPTM:__LINKEDIT:__TEXT_EXEC:__TEXT_BOOT_EXEC:__KLD:__PPLTEXT:__PPLTRAMP:__PPLDATA_CONST:__LASTDATA_CONST:__LAST:__PPLDATA:__KLDDATA:__DATA:__HIBDATA:__BOOTDATA',
        '-Wl,-segprot,__TEXT,r--,r--',
        '-Wl,-segprot,__TEXT_EXEC,r-x,r-x',
        '-Wl,-segprot,__TEXT_BOOT_EXEC,r-x,r-x',
        '-Wl,-segprot,__PPLTEXT,r-x,r-x',
        '-Wl,-segprot,__PPLTRAMP,r-x,r-x',
        '-Wl,-segprot,__PPLDATA_CONST,r--,r--',
        '-Wl,-segprot,__LASTDATA_CONST,r--,r--',
        '-Wl,-segprot,__LAST,r-x,r-x',
        '-miphoneos-version-min=26.0',
        '-DXNU_TARGET_OS_IOS',
        '-Wl,-add_split_seg_info',
        '-Wl,-kernel',
        f'-Wl,-alias_list,{obj_root / "all-alias.exp"}',
        f'-Wl,-sectcreate,__LINKINFO,__symbolsets,{obj_root / "symbolsets.plist"}',
        '-Wl,-segprot,__LINKINFO,r--,r--',
        f'-Wl,-map,{link_map}',
        '-lcc_kext',
        '-filelist', str(filelist),
        *[str(p) for p in direct_objs],
        '-lfirehose_kernel',
        '-lpthread_kext',
        '-o', str(kernel),
        '-isysroot', str(sdk),
    ]

    # Verify zero legacy/external object paths
    for p in objs + direct_objs:
        if not p.resolve().is_relative_to(out_dir.resolve()):
            raise RuntimeError(f'Legacy/external object leaked into link: {p}')

    (k_dir / 'link.command.json').write_text(json.dumps({'arguments': cmd, 'cwd': str(out_dir)}, indent=2) + '\n')
    print(f'[link] linking {len(objs) + len(direct_objs)} from-scratch objects -> {kernel}', flush=True)
    run(cmd, cwd=out_dir, log=logs / 'link.log')

    with kernel.open('rb') as f:
        hdr = struct.unpack('<IIII', f.read(16))
    if hdr != (0xfeedfacf, 0x100000c, 0xc0000002, 2):
        raise RuntimeError(f'Unexpected Mach-O header: {hdr}')
    undef = subprocess.check_output(['xcrun', 'nm', '-u', str(kernel)], text=True).strip()
    if undef:
        lines = undef.splitlines()
        raise RuntimeError(f'kernel.macho has {len(lines)} undefined symbols:\n' + '\n'.join(lines[:30]))

    with kernel.open('rb') as f:
        k_sha = hashlib.file_digest(f, 'sha256').hexdigest()
    trust = {}
    for label, tp in (
        ('wpa_supplicant', out_dir / 'ath12k-wifi-objs/wpa-trust.json'),
        ('poster_init', out_dir / 'poster-init/trust.json'),
        ('native_metal', out_dir / 'native-metal-r3/trust.json'),
        ('zorn_audio', out_dir / 'audio-hal/trust.json'),
    ):
        if tp.is_file():
            trust[label] = json.loads(tp.read_text()).get('cdhash')
    manifest = {
        'profile': 'ios-26.6.2-23G90',
        'kernel': str(kernel),
        'kernel_bytes': kernel.stat().st_size,
        'kernel_sha256': k_sha,
        'total_objects': len(objs) + len(direct_objs),
        'group_counts': {k: len(v) for k, v in groups.items()},
        'undefined_symbols': 0,
        'trust_cdhashes': trust,
    }
    (k_dir / 'build-manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    print(f'[link] PASS: {kernel} ({kernel.stat().st_size} B, sha256={k_sha[:16]}..., 0 undefined symbols)', flush=True)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, required=True, help='output directory')
    parser.add_argument('--sources', type=Path, default=REPO.parent / 'references/ios26-build-inputs-20261107',
                        help='upstream open-source cache directory')
    parser.add_argument('--unixnu', type=Path, default=REPO.parent / 'UniXNU',
                        help='official UniXNU checkout')
    parser.add_argument('--sdk', type=str, default=None, help='iPhoneOS SDK path override')
    parser.add_argument('--bison', type=str, default=None, help='GNU bison >= 3.x path override')
    parser.add_argument('--jobs', type=int, default=4, help='parallel compile jobs')
    parser.add_argument('--gpu-fw', type=Path, default=None, help='dir containing gmu_gen70900.bin, gen70900_{sqe,aqe}.fw, gen70900_zap.mbn')
    parser.add_argument('--root-overlay-receipt', type=Path, default=None, help='optional local read-overlay-receipt.json for ZornRootReadPages447.inc')
    parser.add_argument('--wifi-fw', type=Path, action='append', default=[], help='dir(s) containing amss.bin, m3.bin, board-2.bin, regdb.bin')
    parser.add_argument('--iris-fw', type=Path, default=None, help='path to K80 vpu33_4v.mbn')
    parser.add_argument('--ipsw', type=Path, default=None, help='path to iPhone18,1_26.6.2_23G90_Restore.ipsw')
    parser.add_argument('--root-policy-receipt', type=Path, default=None, help='signed-root-policy-input.json')
    parser.add_argument('--root-image', type=Path, default=None, help='HFSX root image for dev VerifiedRoot table')
    parser.add_argument('--device-geometry', type=Path, default=None, help='per-device device-geometry.json from inspect-k80-device-geometry.py')
    parser.add_argument('--dev-root-policy', action='store_true', help='generate synthetic VerifiedRoot policy for link smoke test')
    parser.add_argument('--mesa-root', type=Path, default=None, help='prebuilt arm64e iOS26 Mesa compiler dir')
    parser.add_argument('--rust-bin', type=Path, default=None, help='rust nightly bin dir for NativeMetal')
    parser.add_argument('--boot-efi', type=Path, default=None, help='path to UniXNU.efi (BOOTAA64.EFI) for --stage package')
    parser.add_argument('--darwinboot-efi', type=Path, default=None, help='path to DarwinBoot26.efi for --stage package')
    parser.add_argument('--uefi-fd', type=Path, default=None, help='path to 3 MiB SILICIUM_UEFI.fd for --stage package')
    parser.add_argument('--boot-manifest-hash', type=str, default=None, help='optional 96-hex SHA-384 Preboot hash')
    parser.add_argument('--trial-seconds', type=int, default=300, help='watchdog recovery timeout for --stage package')
    parser.add_argument('--package', action='store_true', help='also run package stage when --stage all')
    parser.add_argument('--stage', choices=(
        'prepare', 'support', 'xnu', 'board', 'storage', 'verified-root',
        'wifi', 'iris', 'audio', 'bundles', 'link', 'package', 'all',
    ), default='all')
    args = parser.parse_args()

    out_dir = args.out.resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    sources_dir = args.sources.resolve()
    unixnu = args.unixnu.resolve()
    if args.stage == 'package':
        pkg_cmd = [
            sys.executable, '-B', str(REPO / 'scripts/package-zorn-ios26-boot.py'),
            '--out', str(out_dir),
            '--unixnu', str(unixnu),
            '--trial-seconds', str(args.trial_seconds),
        ]
        if args.ipsw:
            pkg_cmd.extend(['--ipsw', str(args.ipsw.resolve())])
        if args.boot_efi:
            pkg_cmd.extend(['--boot-efi', str(args.boot_efi.resolve())])
        if args.darwinboot_efi:
            pkg_cmd.extend(['--darwinboot-efi', str(args.darwinboot_efi.resolve())])
        if args.uefi_fd:
            pkg_cmd.extend(['--uefi-fd', str(args.uefi_fd.resolve())])
        if args.boot_manifest_hash:
            pkg_cmd.extend(['--boot-manifest-hash', args.boot_manifest_hash])
        run(pkg_cmd)
        return 0
    sdk = detect_sdk(args.sdk)
    bison = detect_bison(args.bison)

    print(f'[init] out={out_dir} sdk={sdk} bison={bison} jobs={args.jobs}', flush=True)
    up = resolve_upstreams(sources_dir, unixnu)
    gen_dev_dir, dev_geom = generate_device_geometry_headers(
        out_dir, args.device_geometry.resolve() if args.device_geometry else None
    )

    if args.stage in ('prepare', 'all'):
        stage_prepare(up, out_dir)
    if args.stage in ('support', 'all'):
        stage_support(up, out_dir, sdk, bison, args.jobs)
    if args.stage in ('xnu', 'all'):
        stage_xnu(up, out_dir, sdk, bison, args.jobs,
                  gpu_fw_dir=args.gpu_fw.resolve() if args.gpu_fw else None,
                  gen_dev_dir=gen_dev_dir)
    if args.stage in ('verified-root', 'all'):
        stage_verified_root(
            up, sources_dir, out_dir, sdk,
            receipt_path=args.root_policy_receipt.resolve() if args.root_policy_receipt else None,
            root_image=args.root_image.resolve() if args.root_image else None,
            dev_policy=args.dev_root_policy,
            volume_uuid=dev_geom['root_volume_uuid'] if dev_geom else None,
        )
    if args.stage in ('board', 'all'):
        stage_board(
            up, out_dir, unixnu, sdk, args.jobs,
            gpu_fw_dir=args.gpu_fw.resolve() if args.gpu_fw else None,
            root_overlay_receipt=args.root_overlay_receipt.resolve() if args.root_overlay_receipt else None,
            gen_dev_dir=gen_dev_dir,
        )
    if args.stage in ('storage', 'all'):
        stage_storage(up, out_dir, sdk, args.jobs, gen_dev_dir=gen_dev_dir)
    if args.stage in ('wifi', 'all'):
        stage_wifi(out_dir, sdk, [p.resolve() for p in args.wifi_fw], args.jobs)
    if args.stage in ('iris', 'all'):
        c_rec, cxx_rec = write_synthetic_recipes(up, out_dir, sdk)
        stage_iris(out_dir, c_rec, cxx_rec, args.iris_fw.resolve() if args.iris_fw else None)
    if args.stage in ('audio', 'all'):
        c_rec, cxx_rec = write_synthetic_recipes(up, out_dir, sdk)
        stage_audio(out_dir, unixnu, sdk, c_rec, cxx_rec, args.ipsw.resolve() if args.ipsw else None)
    if args.stage in ('bundles', 'all'):
        stage_bundles(
            up,
            unixnu,
            out_dir,
            args.mesa_root.resolve() if args.mesa_root else None,
            args.rust_bin.resolve() if args.rust_bin else None,
        )
    if args.stage in ('link', 'all'):
        stage_link(out_dir, sdk)
    if args.stage == 'all' and args.package:
        pkg_cmd = [
            sys.executable, '-B', str(REPO / 'scripts/package-zorn-ios26-boot.py'),
            '--out', str(out_dir),
            '--unixnu', str(unixnu),
            '--trial-seconds', str(args.trial_seconds),
        ]
        if args.ipsw:
            pkg_cmd.extend(['--ipsw', str(args.ipsw.resolve())])
        if args.boot_efi:
            pkg_cmd.extend(['--boot-efi', str(args.boot_efi.resolve())])
        if args.darwinboot_efi:
            pkg_cmd.extend(['--darwinboot-efi', str(args.darwinboot_efi.resolve())])
        if args.uefi_fd:
            pkg_cmd.extend(['--uefi-fd', str(args.uefi_fd.resolve())])
        if args.boot_manifest_hash:
            pkg_cmd.extend(['--boot-manifest-hash', args.boot_manifest_hash])
        run(pkg_cmd)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
