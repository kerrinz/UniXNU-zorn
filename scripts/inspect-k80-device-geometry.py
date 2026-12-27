#!/usr/bin/env python3
"""Inspect a Redmi K80 (zorn) UFS sda GPT and optional HFSX root image.

Strictly read-only when querying a device in Recovery over ADB. Emits a
device-geometry.json file consumed by build-zorn-ios26-kernel.py --device-geometry
so any K80 storage size (256 GB / 512 GB / 1 TB) and freshly built HFSX root
image binds cleanly without editing source headers by hand.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import uuid
import zlib

BLOCK_BYTES = 4096
GPT_HEADER_BYTES = 92
GPT_ENTRY_BYTES = 128
HFS_UUID_NAMESPACE = uuid.UUID('B3E20F39-F292-11D6-97A4-00306543ECAC')

DEFAULT_LOG_RELATIVE_LBA = 2291712            # 9,386,852,352 B inside unixnu
DEFAULT_LEGACY_DATA_START = 17179869184       # 16 GiB
DEFAULT_LEGACY_DATA_END = 25770070016         # 24 GiB - 782 KiB
DEFAULT_ROOT_RELATIVE_BYTE_START = 25770852352
DEFAULT_ROOT_BYTES = 34359738368              # 32 GiB
DEFAULT_PERSISTENT_DATA_RELATIVE_LBA = 59 * 262144  # 15,466,496 (59 GiB)
MIN_UNIXNU_BLOCKS = 64 * 262144               # 64 GiB (16,777,216 x 4 KiB)
DEFAULT_LINUX_FS_TYPE_GUID = '0fc63daf-8483-4772-8e79-3d69d8477de4'


def guid_bytes_to_str(raw: bytes) -> str:
    if len(raw) != 16:
        raise ValueError(f'Expected 16-byte GPT GUID, got {len(raw)}')
    return str(uuid.UUID(bytes_le=raw))


def guid_str_to_bytes(text: str) -> bytes:
    return uuid.UUID(text).bytes_le


def hfs_volume_uuid(volume_id_8b: bytes) -> str:
    if len(volume_id_8b) != 8:
        raise ValueError('Expected 8-byte HFSX volume ID')
    digest = bytearray(hashlib.md5(HFS_UUID_NAMESPACE.bytes + volume_id_8b).digest())
    digest[6] = (digest[6] & 0x0f) | 0x30
    digest[8] = (digest[8] & 0x3f) | 0x80
    return str(uuid.UUID(bytes=bytes(digest)))


def inspect_hfsx_root(path: Path, skip_sha256: bool = False) -> dict:
    path = path.resolve(strict=True)
    size = path.stat().st_size
    if size < 4096 or (size % 65536) != 0:
        raise ValueError(f'Root image size must be a positive multiple of 64 KiB: {size}')
    with path.open('rb') as f:
        page = f.read(4096)
    if page[1024:1026] != b'HX' or struct.unpack_from('>H', page, 1026)[0] != 5:
        raise ValueError(f'{path}: not an HFSX (version 5) volume image')
    block_size = struct.unpack_from('>I', page, 1064)[0]
    total_blocks = struct.unpack_from('>I', page, 1068)[0]
    if block_size != BLOCK_BYTES:
        raise ValueError(f'{path}: expected 4096-byte HFSX allocation blocks, got {block_size}')
    if total_blocks * block_size != size:
        raise ValueError(
            f'{path}: HFSX header blocks ({total_blocks} * {block_size}) != file size ({size})'
        )
    vol_id = page[1128:1136]
    vol_uuid = hfs_volume_uuid(vol_id)
    sha256 = None
    if not skip_sha256:
        h = hashlib.sha256()
        with path.open('rb') as f:
            for chunk in iter(lambda: f.read(4 << 20), b''):
                h.update(chunk)
        sha256 = h.hexdigest()
    return {
        'root_bytes': size,
        'root_blocks': total_blocks,
        'root_hfs_volume_id_hex': vol_id.hex(),
        'root_volume_uuid': vol_uuid,
        'root_image_sha256': sha256,
    }


def parse_gpt_header(hdr_block: bytes) -> dict:
    if len(hdr_block) < GPT_HEADER_BYTES:
        raise ValueError('GPT header block too short')
    hdr = hdr_block[:GPT_HEADER_BYTES]
    if hdr[:8] != b'EFI PART':
        raise ValueError('Missing EFI PART GPT signature')
    rev, hdr_size, hdr_crc, reserved = struct.unpack_from('<IIII', hdr, 8)
    if rev != 0x00010000 or hdr_size != GPT_HEADER_BYTES or reserved != 0:
        raise ValueError(f'Unexpected GPT header fields: rev=0x{rev:x} size={hdr_size} rsv={reserved}')
    check_buf = bytearray(hdr)
    struct.pack_into('<I', check_buf, 16, 0)
    calc_crc = zlib.crc32(check_buf) & 0xffffffff
    if calc_crc != hdr_crc:
        raise ValueError(f'GPT header CRC mismatch: header=0x{hdr_crc:08x} calc=0x{calc_crc:08x}')
    (
        current_lba,
        backup_lba,
        first_usable_lba,
        last_usable_lba,
    ) = struct.unpack_from('<QQQQ', hdr, 24)
    disk_guid = guid_bytes_to_str(hdr[56:72])
    entries_lba, entry_count, entry_size, entries_crc = struct.unpack_from('<QIII', hdr, 72)
    if entry_size != GPT_ENTRY_BYTES or entry_count == 0 or entry_count > 256:
        raise ValueError(f'Unsupported GPT entries layout: count={entry_count} size={entry_size}')
    return {
        'current_lba': current_lba,
        'backup_lba': backup_lba,
        'first_usable_lba': first_usable_lba,
        'last_usable_lba': last_usable_lba,
        'disk_guid': disk_guid,
        'entries_lba': entries_lba,
        'entry_count': entry_count,
        'entry_size': entry_size,
        'entries_crc': entries_crc,
    }


def parse_gpt_entries(entries_bytes: bytes, hdr: dict) -> list[dict]:
    table_bytes = hdr['entry_count'] * hdr['entry_size']
    if len(entries_bytes) < table_bytes:
        raise ValueError(f'GPT entry array truncated: need {table_bytes} B, got {len(entries_bytes)} B')
    raw_table = entries_bytes[:table_bytes]
    calc_crc = zlib.crc32(raw_table) & 0xffffffff
    if calc_crc != hdr['entries_crc']:
        raise ValueError(f'GPT entries CRC mismatch: header=0x{hdr["entries_crc"]:08x} calc=0x{calc_crc:08x}')
    parts = []
    for i in range(hdr['entry_count']):
        ent = raw_table[i * GPT_ENTRY_BYTES:(i + 1) * GPT_ENTRY_BYTES]
        if ent[:16] == b'\x00' * 16:
            continue
        first_lba, last_lba, attrs = struct.unpack_from('<QQQ', ent, 32)
        name_raw = ent[56:128].decode('utf-16le').split('\x00', 1)[0]
        parts.append({
            'index': i,
            'name': name_raw,
            'type_guid': guid_bytes_to_str(ent[0:16]),
            'unique_guid': guid_bytes_to_str(ent[16:32]),
            'first_lba': first_lba,
            'last_lba': last_lba,
            'attributes': attrs,
        })
    return parts


def adb_exec_out(serial: str, remote_cmd: str) -> bytes:
    cmd = ['adb', '-s', serial, 'exec-out', 'sh', '-c', remote_cmd]
    res = subprocess.run(cmd, capture_output=True)
    if res.returncode != 0:
        raise RuntimeError(
            f'adb command failed (rc={res.returncode}): {remote_cmd}\n'
            f'{res.stderr.decode(errors="replace")}'
        )
    return res.stdout


def read_live_k80_gpt(serial: str) -> tuple[dict, list[dict], dict, list[dict], int]:
    # Strictly read-only checks on Recovery device
    state = subprocess.check_output(['adb', '-s', serial, 'get-state'], text=True).strip()
    if state != 'recovery':
        raise RuntimeError(f'Device {serial} must be in recovery mode (got state={state!r})')
    dev_name = adb_exec_out(serial, 'getprop ro.product.device').decode(errors='replace').strip()
    if dev_name and dev_name != 'zorn':
        print(f'[warn] ro.product.device={dev_name!r} (expected zorn)', file=sys.stderr)

    sec_info = adb_exec_out(
        serial,
        'cat /sys/block/sda/queue/logical_block_size && cat /sys/block/sda/size',
    ).decode().strip().splitlines()
    if len(sec_info) != 2:
        raise RuntimeError(f'Unexpected /sys/block/sda output: {sec_info}')
    logical_bs = int(sec_info[0])
    sectors_512 = int(sec_info[1])
    if logical_bs != BLOCK_BYTES:
        raise RuntimeError(f'Expected 4096-byte UFS logical sectors on sda, got {logical_bs}')
    total_lbas = (sectors_512 * 512) // BLOCK_BYTES

    # Read primary GPT (LBAs 1..9 = header + up to 256 entries = 8 blocks)
    prim_raw = adb_exec_out(serial, 'dd if=/dev/block/sda bs=4096 skip=1 count=9 2>/dev/null')
    if len(prim_raw) < 2 * BLOCK_BYTES:
        raise RuntimeError(f'Primary GPT read truncated: {len(prim_raw)} B')
    prim_hdr = parse_gpt_header(prim_raw[:BLOCK_BYTES])
    if prim_hdr['current_lba'] != 1 or prim_hdr['entries_lba'] != 2:
        raise RuntimeError(f'Unexpected primary GPT LBA layout: {prim_hdr}')
    prim_entry_blocks = (prim_hdr['entry_count'] * GPT_ENTRY_BYTES + BLOCK_BYTES - 1) // BLOCK_BYTES
    prim_parts = parse_gpt_entries(prim_raw[BLOCK_BYTES:(1 + prim_entry_blocks) * BLOCK_BYTES], prim_hdr)

    # Read backup GPT header & entries
    bkp_hdr_lba = prim_hdr['backup_lba']
    if bkp_hdr_lba != total_lbas - 1:
        raise RuntimeError(f'Backup GPT LBA {bkp_hdr_lba} != sda_total_lbas - 1 ({total_lbas - 1})')
    bkp_hdr_raw = adb_exec_out(
        serial, f'dd if=/dev/block/sda bs=4096 skip={bkp_hdr_lba} count=1 2>/dev/null'
    )
    bkp_hdr = parse_gpt_header(bkp_hdr_raw)
    if bkp_hdr['current_lba'] != bkp_hdr_lba or bkp_hdr['backup_lba'] != 1:
        raise RuntimeError(f'Backup GPT header mismatch: {bkp_hdr}')
    bkp_entry_blocks = (bkp_hdr['entry_count'] * GPT_ENTRY_BYTES + BLOCK_BYTES - 1) // BLOCK_BYTES
    bkp_entries_raw = adb_exec_out(
        serial,
        f'dd if=/dev/block/sda bs=4096 skip={bkp_hdr["entries_lba"]} count={bkp_entry_blocks} 2>/dev/null',
    )
    bkp_parts = parse_gpt_entries(bkp_entries_raw, bkp_hdr)
    return prim_hdr, prim_parts, bkp_hdr, bkp_parts, total_lbas


def find_and_validate_partition(
    prim_hdr: dict,
    prim_parts: list[dict],
    bkp_hdr: dict,
    bkp_parts: list[dict],
    part_name: str,
) -> dict:
    if prim_hdr['entry_count'] != bkp_hdr['entry_count']:
        raise ValueError('Primary and backup GPT entry_count differ')
    p_matches = [p for p in prim_parts if p['name'] == part_name]
    b_matches = [p for p in bkp_parts if p['name'] == part_name]
    if len(p_matches) != 1 or len(b_matches) != 1:
        raise ValueError(
            f'Expected exactly 1 partition named {part_name!r} in both GPT copies '
            f'(primary={len(p_matches)}, backup={len(b_matches)})'
        )
    target = p_matches[0]
    if target != b_matches[0]:
        raise ValueError(f'Primary and backup GPT entries for {part_name!r} differ')
    if target['attributes'] != 0:
        raise ValueError(f'Partition {part_name!r} must have attributes == 0 (got {target["attributes"]})')
    # Check non-overlap & unique GUID against every other entry
    for other in prim_parts:
        if other['index'] == target['index']:
            continue
        if other['unique_guid'] == target['unique_guid']:
            raise ValueError(f'Duplicate partition unique GUID with {other["name"]!r}')
        if other['first_lba'] <= target['last_lba'] and other['last_lba'] >= target['first_lba']:
            raise ValueError(f'Partition {part_name!r} overlaps {other["name"]!r}')
    return target


def build_geometry(
    *,
    sda_total_lbas: int,
    backup_header_lba: int,
    backup_entries_lba: int,
    gpt_entry_count: int,
    unixnu_first_lba: int,
    unixnu_last_lba: int,
    unixnu_type_guid: str,
    unixnu_unique_guid: str,
    root_info: dict | None,
    source_kind: str,
) -> dict:
    part_blocks = unixnu_last_lba - unixnu_first_lba + 1
    part_bytes = part_blocks * BLOCK_BYTES
    if part_blocks < MIN_UNIXNU_BLOCKS:
        raise ValueError(
            f'unixnu partition too small: {part_blocks} blocks ({part_bytes / (1<<30):.2f} GiB); '
            f'need at least 64 GiB ({MIN_UNIXNU_BLOCKS} blocks)'
        )
    if unixnu_last_lba >= 0xffffffff:
        raise ValueError(f'unixnu_last_lba ({unixnu_last_lba}) exceeds 32-bit UFS LBA limit')
    if backup_header_lba >= 0xffffffff or backup_entries_lba >= 0xffffffff:
        raise ValueError('Backup GPT LBAs exceed 32-bit LBA limit')

    root_bytes = root_info['root_bytes'] if root_info else DEFAULT_ROOT_BYTES
    root_blocks = root_info['root_blocks'] if root_info else (DEFAULT_ROOT_BYTES // BLOCK_BYTES)
    root_rel = DEFAULT_ROOT_RELATIVE_BYTE_START
    root_abs = unixnu_first_lba * BLOCK_BYTES + root_rel
    if root_rel + root_bytes > part_bytes:
        raise ValueError('Root window exceeds unixnu partition size')
    if (root_abs >> 12) + ((root_bytes >> 12) - 1) > 0xffffffff:
        raise ValueError('Root window exceeds 32-bit LBA limit')
    writable_blocks = (4 << 30) // BLOCK_BYTES + 33
    if DEFAULT_PERSISTENT_DATA_RELATIVE_LBA + writable_blocks > part_blocks:
        raise ValueError('Persistent 4 GiB Data window at 59 GiB exceeds unixnu partition size')

    return {
        'schema_version': 1,
        'source': source_kind,
        'block_bytes': BLOCK_BYTES,
        'sda_total_lbas': sda_total_lbas,
        'backup_header_lba': backup_header_lba,
        'backup_entries_lba': backup_entries_lba,
        'gpt_entry_count': gpt_entry_count,
        'unixnu_partition_name': 'unixnu',
        'unixnu_first_lba': unixnu_first_lba,
        'unixnu_last_lba': unixnu_last_lba,
        'unixnu_partition_bytes': part_bytes,
        'unixnu_type_guid': unixnu_type_guid,
        'unixnu_unique_guid': unixnu_unique_guid,
        'log_relative_lba': DEFAULT_LOG_RELATIVE_LBA,
        'log_absolute_lba': unixnu_first_lba + DEFAULT_LOG_RELATIVE_LBA,
        'legacy_data_relative_start': DEFAULT_LEGACY_DATA_START,
        'legacy_data_relative_end': DEFAULT_LEGACY_DATA_END,
        'persistent_data_relative_lba': DEFAULT_PERSISTENT_DATA_RELATIVE_LBA,
        'persistent_data_absolute_lba': unixnu_first_lba + DEFAULT_PERSISTENT_DATA_RELATIVE_LBA,
        'root_mdev_index': 0,
        'root_relative_byte_start': root_rel,
        'root_absolute_byte_start': root_abs,
        'root_bytes': root_bytes,
        'root_blocks': root_blocks,
        'root_hfs_volume_id_hex': (
            root_info['root_hfs_volume_id_hex'] if root_info else '8edbf1e3973f223d'
        ),
        'root_volume_uuid': (
            root_info['root_volume_uuid'] if root_info else '076e22f1-2ac1-3cc9-8bcd-c7c03b76f32b'
        ),
        'root_image_sha256': (
            root_info['root_image_sha256']
            if (root_info and root_info.get('root_image_sha256'))
            else '951d3de636fb50a26886ac6b07e24db5bf3da6a0b58be2706542f28339fca301'
        ),
    }


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__)
    src = p.add_mutually_exclusive_group(required=True)
    src.add_argument('--adb-serial', help='read sda GPT strictly read-only from Recovery device')
    src.add_argument('--gpt-primary', type=Path, help='offline raw primary GPT dump (LBAs 1..9)')
    src.add_argument('--manual', action='store_true', help='construct geometry from explicit CLI flags')

    p.add_argument('--gpt-backup', type=Path, help='offline raw backup GPT dump (entries + header)')
    p.add_argument('--sda-total-lbas', type=int, help='total 4 KiB LBAs of sda (required for --manual)')
    p.add_argument('--gpt-entry-count', type=int, default=64, help='GPT entry count (default: 64)')
    p.add_argument('--unixnu-first-lba', type=int, help='first 4 KiB LBA of unixnu (for --manual)')
    p.add_argument('--unixnu-last-lba', type=int, help='last 4 KiB LBA of unixnu (for --manual)')
    p.add_argument('--unixnu-type-guid', default=DEFAULT_LINUX_FS_TYPE_GUID)
    p.add_argument('--unixnu-unique-guid', help='unique GPT GUID of unixnu (for --manual)')
    p.add_argument('--partition-name', default='unixnu', help='GPT partition name (default: unixnu)')
    p.add_argument('--root-image', type=Path, default=None, help='optional HFSX root image to bind')
    p.add_argument('--skip-root-sha256', action='store_true', help='skip hashing 32 GiB root image')
    p.add_argument('--out', type=Path, required=True, help='output device-geometry.json path')
    args = p.parse_args()

    root_info = None
    if args.root_image is not None:
        print(f'[geom] Inspecting HFSX root image {args.root_image} ...')
        root_info = inspect_hfsx_root(args.root_image, skip_sha256=args.skip_root_sha256)

    if args.adb_serial:
        prim_hdr, prim_parts, bkp_hdr, bkp_parts, total_lbas = read_live_k80_gpt(args.adb_serial)
        target = find_and_validate_partition(prim_hdr, prim_parts, bkp_hdr, bkp_parts, args.partition_name)
        geom = build_geometry(
            sda_total_lbas=total_lbas,
            backup_header_lba=bkp_hdr['current_lba'],
            backup_entries_lba=bkp_hdr['entries_lba'],
            gpt_entry_count=prim_hdr['entry_count'],
            unixnu_first_lba=target['first_lba'],
            unixnu_last_lba=target['last_lba'],
            unixnu_type_guid=target['type_guid'],
            unixnu_unique_guid=target['unique_guid'],
            root_info=root_info,
            source_kind='adb-recovery-readonly',
        )
    elif args.gpt_primary:
        if not args.gpt_backup:
            p.error('--gpt-primary requires --gpt-backup')
        prim_raw = args.gpt_primary.read_bytes()
        prim_hdr = parse_gpt_header(prim_raw[:BLOCK_BYTES])
        prim_entry_blocks = (prim_hdr['entry_count'] * GPT_ENTRY_BYTES + BLOCK_BYTES - 1) // BLOCK_BYTES
        prim_parts = parse_gpt_entries(prim_raw[BLOCK_BYTES:(1 + prim_entry_blocks) * BLOCK_BYTES], prim_hdr)

        bkp_raw = args.gpt_backup.read_bytes()
        bkp_hdr = parse_gpt_header(bkp_raw[-BLOCK_BYTES:])
        bkp_entry_blocks = (bkp_hdr['entry_count'] * GPT_ENTRY_BYTES + BLOCK_BYTES - 1) // BLOCK_BYTES
        bkp_parts = parse_gpt_entries(bkp_raw[:bkp_entry_blocks * BLOCK_BYTES], bkp_hdr)
        target = find_and_validate_partition(prim_hdr, prim_parts, bkp_hdr, bkp_parts, args.partition_name)
        geom = build_geometry(
            sda_total_lbas=bkp_hdr['current_lba'] + 1,
            backup_header_lba=bkp_hdr['current_lba'],
            backup_entries_lba=bkp_hdr['entries_lba'],
            gpt_entry_count=prim_hdr['entry_count'],
            unixnu_first_lba=target['first_lba'],
            unixnu_last_lba=target['last_lba'],
            unixnu_type_guid=target['type_guid'],
            unixnu_unique_guid=target['unique_guid'],
            root_info=root_info,
            source_kind='offline-gpt-dump',
        )
    else:
        for req in ('sda_total_lbas', 'unixnu_first_lba', 'unixnu_last_lba', 'unixnu_unique_guid'):
            if getattr(args, req) is None:
                p.error(f'--manual requires --{req.replace("_", "-")}')
        entry_blocks = (args.gpt_entry_count * GPT_ENTRY_BYTES + BLOCK_BYTES - 1) // BLOCK_BYTES
        bkp_hdr_lba = args.sda_total_lbas - 1
        bkp_ent_lba = bkp_hdr_lba - entry_blocks
        geom = build_geometry(
            sda_total_lbas=args.sda_total_lbas,
            backup_header_lba=bkp_hdr_lba,
            backup_entries_lba=bkp_ent_lba,
            gpt_entry_count=args.gpt_entry_count,
            unixnu_first_lba=args.unixnu_first_lba,
            unixnu_last_lba=args.unixnu_last_lba,
            unixnu_type_guid=args.unixnu_type_guid,
            unixnu_unique_guid=args.unixnu_unique_guid,
            root_info=root_info,
            source_kind='manual',
        )

    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(geom, indent=2) + '\n')
    print(json.dumps(geom, indent=2))
    print(f'[geom] Wrote {args.out}')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
