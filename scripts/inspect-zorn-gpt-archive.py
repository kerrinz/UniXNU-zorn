#!/usr/bin/env python3
"""Compare archived K80 GPT windows without accessing the device or an image writer."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import stat
import struct
import uuid
import zlib


LBA_BYTES = 4096
WINDOWS = {'primary': (6, 1), 'backup': (5, 4)}
HEADER = struct.Struct('<8s4I4Q16sQ3I')
ENTRY = struct.Struct('<16s16sQQQ72s')


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def read_window(path, role):
    size = WINDOWS[role][0] * LBA_BYTES
    # Only a local regular file of the exact capture size can be inspected.
    # O_NONBLOCK also prevents an unexpected FIFO from blocking the open.
    before = path.lstat()
    require(stat.S_ISREG(before.st_mode) and before.st_size == size, f'Expected a {role} GPT capture')
    with os.fdopen(os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK), 'rb') as stream:
        info = os.fstat(stream.fileno())
        require((before.st_dev, before.st_ino) == (info.st_dev, info.st_ino), 'GPT capture changed during open')
        require(stat.S_ISREG(info.st_mode) and info.st_size == size, f'Expected a {role} GPT capture')
        data = stream.read(size + 1)
    require(len(data) == size, f'Truncated or expanded {role} GPT capture')
    return data, dict(path=str(path.resolve()), bytes=size, sha256=hashlib.sha256(data).hexdigest())


def parse(data, role):
    blocks, header_index = WINDOWS[role]
    require(len(data) == blocks * LBA_BYTES, f'{role} GPT window length differs')
    offset = header_index * LBA_BYTES
    (signature, revision, hbytes, hcrc, reserved, current, opposite, first, last, guid,
     table_lba, count, entry_bytes, tcrc) = HEADER.unpack_from(data, offset)
    require(signature == b'EFI PART' and revision == 0x10000 and hbytes == HEADER.size and reserved == 0,
            f'{role} GPT header format differs')
    require(first <= last and ((current == 1 and last < opposite) if role == 'primary'
                               else (opposite == 1 and last < current)), f'{role} GPT LBA pair differs')
    hdr = data[offset:offset+hbytes]
    require(zlib.crc32(hdr[:16] + bytes(4) + hdr[20:]) == hcrc, f'{role} GPT header CRC differs')
    require(count == 64 and entry_bytes == ENTRY.size, f'{role} GPT partition array format differs')
    base_lba = current - header_index
    table_offset = (table_lba - base_lba) * LBA_BYTES
    table_end = table_offset + count * ENTRY.size
    require(0 <= table_offset < table_end <= len(data)
            and (table_end <= offset or offset + LBA_BYTES <= table_offset)
            and ((table_lba > current and table_lba + 2 <= first) if role == 'primary'
                 else (last < table_lba and table_lba + 2 <= current)),
            f'{role} GPT partition array extent differs')
    table = data[table_offset:table_end]
    require(zlib.crc32(table) == tcrc, f'{role} GPT partition CRC differs')
    entries = {}
    partition_ids = set()
    for index, (type_id, part_id, start, stop, attrs, name) in enumerate(ENTRY.iter_unpack(table), 1):
        if type_id == bytes(16):
            continue
        require(part_id != bytes(16) and part_id not in partition_ids and first <= start <= stop <= last,
                f'{role} invalid partition entry {index}')
        partition_ids.add(part_id)
        entries[index] = dict(name=name.decode('utf-16le').split('\0', 1)[0],
                              type_guid=str(uuid.UUID(bytes_le=type_id)), unique_guid=str(uuid.UUID(bytes_le=part_id)),
                              first_lba=start, last_lba=stop, attributes=f'0x{attrs:016x}')
    ordered = sorted(entries.values(), key=lambda partition: partition['first_lba'])
    require(all(a['last_lba'] < b['first_lba'] for a,b in zip(ordered, ordered[1:])),
            f'{role} GPT partitions overlap')
    return dict(header_offset=offset, table_offset=table_offset, current_lba=current, alternate_lba=opposite,
                first_usable=first, last_usable=last, disk_guid=str(uuid.UUID(bytes_le=guid)),
                header_crc32=f'0x{hcrc:08x}', array_crc32=f'0x{tcrc:08x}', array=table, entries=entries)


def compatible_pair(primary, backup):
    return (primary['current_lba'] == backup['alternate_lba']
            and primary['alternate_lba'] == backup['current_lba']
            and all(primary[field] == backup[field] for field in ('disk_guid', 'first_usable', 'last_usable', 'array')))


def delta(before, after, role):
    old, new = parse(before, role), parse(after, role)
    fields = old['entries'].keys() | new['entries'].keys()
    changes = []
    for ordinal in sorted(fields):
        a, b = old['entries'].get(ordinal), new['entries'].get(ordinal)
        if a == b:
            continue
        row = dict(ordinal=ordinal, before=a, after=b)
        if a and b:
            mask = int(a['attributes'], 16) ^ int(b['attributes'], 16)
            row['changed_attribute_bits'] = [bit for bit in range(64) if mask & (1 << bit)]
            row['attributes_only'] = all(b[key] == a[key] for key in a if key != 'attributes')
        changes.append(row)
    differing = [i for i, (a,b) in enumerate(zip(before, after, strict=True)) if a != b]
    allowed = set(range(old['header_offset']+16, old['header_offset']+20))
    allowed.update(range(old['header_offset']+88, old['header_offset']+92))
    for row in changes:
        offset = old['table_offset'] + (row['ordinal']-1) * ENTRY.size + 48
        allowed.update(range(offset, offset+8))
    attributes_only = (bool(changes) and old['table_offset'] == new['table_offset']
                       and all(row.get('attributes_only') for row in changes)
                       and set(differing) <= allowed)
    return dict(byte_for_byte_identical=before == after, changed_byte_offsets=differing,
                checksum_verified=True, attributes_only_delta=attributes_only, entry_changes=changes,
                before_header_crc32=old['header_crc32'], after_header_crc32=new['header_crc32'],
                before_array_crc32=old['array_crc32'], after_array_crc32=new['array_crc32'])


def review(ref_primary, ref_backup, observed_primary, observed_backup=None):
    p, b = parse(ref_primary, 'primary'), parse(ref_backup, 'backup')
    require(compatible_pair(p, b), 'Retained primary and backup GPT disagree')
    current = parse(observed_primary, 'primary')
    protected = [row for row in current['entries'].values() if row['name'] in ('userdata', 'unixnu')]
    require(len(protected) == 2 and {row['name'] for row in protected} == {'userdata', 'unixnu'},
            'Observed userdata or unixnu partition identity is ambiguous')
    return dict(retained_pair_agrees=True, observed_pair_agrees=None if observed_backup is None
                else compatible_pair(current, parse(observed_backup, 'backup')),
                primary=delta(ref_primary, observed_primary, 'primary'),
                backup=None if observed_backup is None else delta(ref_backup, observed_backup, 'backup'),
                protected_partitions={row['name']: row for row in protected},
                device_access=False, authorizes_boot=False)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ('reference-primary', 'reference-backup', 'observed-primary'):
        parser.add_argument('--'+arg, type=Path, required=True)
    parser.add_argument('--observed-backup', type=Path)
    args = parser.parse_args()
    versions = {}
    pins = {}
    try:
        for label, path in vars(args).items():
            if path:
                versions[label], pins[label] = read_window(path, label.rsplit('_', 1)[1])
        result = review(versions['reference_primary'], versions['reference_backup'],
                        versions['observed_primary'], versions.get('observed_backup'))
    except (OSError, ValueError) as error:
        parser.exit(1, f'{error}\n')
    result['inputs'] = pins
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
