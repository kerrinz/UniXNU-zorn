#!/usr/bin/env python3
"""Locate the GPT change in archived read receipts for the known K80."""

import argparse
from collections import Counter
from datetime import datetime
import hashlib
import json
from pathlib import Path
import runpy
import subprocess
from zoneinfo import ZoneInfo


HERE = Path(__file__).resolve().parent
SERIAL = '92988a43'
COMMAND = {
    'dd if=/dev/block/sda bs=4096 skip=0 count=6 2>/dev/null': 'primary',
    'dd if=/dev/block/sda bs=4096 skip=64049147 count=5 2>/dev/null': 'backup',
}
TS_ZONE = ZoneInfo('Asia/Shanghai')


def archived_reads(root):
    command = ['rg', '-l', '--no-ignore', '-g', 'command-*.json',
               r'if=/dev/block/sda bs=4096 skip=(0 count=6|64049147 count=5)', str(root)]
    result = subprocess.run(command, text=True, capture_output=True, timeout=90)
    if result.returncode != 0:
        raise ValueError(f'Unable to find archived GPT command receipts: {result.stderr.strip()}')
    return sorted(Path(name).resolve() for name in result.stdout.splitlines())


def layout(table):
    return (tuple(table[k] for k in ('disk_guid', 'current_lba', 'alternate_lba',
                                    'first_usable', 'last_usable')),
            {i: {k: v for k, v in entry.items() if k != 'attributes'} for i, entry in table['entries'].items()})


def command_window(path):
    if path.stat().st_size > 32 * 1024:
        raise ValueError('Archived command receipt exceeds its bound')
    args = json.loads(path.read_bytes()).get('arguments')
    if not isinstance(args, list) or len(args) < 5 or args[-4:-1] != ['-s', SERIAL, 'exec-out']:
        return None
    return COMMAND.get(args[-1])


def audit(root, reference_primary, reference_backup):
    gpt = runpy.run_path(str(HERE/'inspect-zorn-gpt-archive.py'))
    reference_bytes, reference_pins, reference = {}, {}, {}
    for role, path in (('primary', reference_primary), ('backup', reference_backup)):
        reference_bytes[role], reference_pins[role] = gpt['read_window'](path, role)
        reference[role] = gpt['parse'](reference_bytes[role], role)
    if not gpt['compatible_pair'](reference['primary'], reference['backup']):
        raise ValueError('The retained primary and backup GPT do not match')

    counters = Counter()
    seen, differences = {}, []
    index = hashlib.sha256()
    known_layout = {role: layout(table) for role, table in reference.items()}
    for command in archived_reads(root):
        role = command_window(command)
        if role is None:
            counters['other_read_receipt'] += 1
            continue
        path = command.with_suffix('.stdout')
        try:
            observed, pin = gpt['read_window'](path, role)
            table = gpt['parse'](observed, role)
        except (ValueError, OSError):
            counters[f'invalid_or_missing_{role}'] += 1
            continue
        if table['disk_guid'] != reference[role]['disk_guid']:
            counters[f'other_disk_{role}'] += 1
            continue
        same_layout = layout(table) == known_layout[role]
        exact = observed == reference_bytes[role]
        category = 'retained_bytes' if exact else 'retained_layout_other_bytes' if same_layout else 'other_layout'
        counters[f'{role}_{category}'] += 1
        stamp = command.stat().st_mtime_ns
        receipt = dict(command=str(command), role=role, capture=pin, category=category,
                       archive_mtime_local=datetime.fromtimestamp(stamp / 1e9, TS_ZONE).isoformat())
        index.update((json.dumps(receipt, sort_keys=True)+'\n').encode())
        if exact:
            seen[command] = (stamp, receipt)
        elif same_layout:
            differences.append((stamp, dict(receipt, delta=gpt['delta'](reference_bytes[role], observed, role))))

    matched_pairs = []
    for command, (stamp, receipt) in seen.items():
        if receipt['role'] != 'primary':
            continue
        next_number = int(command.stem.rsplit('-', 1)[1]) + 1
        neighbor = seen.get(command.with_name(f'command-{next_number:03d}.json'))
        if neighbor is not None and neighbor[1]['role'] == 'backup' and neighbor[0] >= stamp:
            matched_pairs.append((stamp, neighbor[0], receipt, neighbor[1]))
    matched_pairs.sort(key=lambda item: item[:2])
    differences.sort(key=lambda item: item[0])
    earliest = differences[0] if differences else None
    earlier_pairs = [pair for pair in matched_pairs if earliest is None or pair[1] < earliest[0]]
    latest = earlier_pairs[-1] if earlier_pairs else None
    elapsed = None if not latest or not earliest else (earliest[0]-latest[1]) / 1e9
    return dict(serial=SERIAL, reference=reference_pins, receipt_counts=dict(counters),
                archived_receipt_digest_sha256=index.hexdigest(), adjacent_retained_pairs=len(matched_pairs),
                latest_equal_pair_before_first_same_layout_change=list(latest[2:]) if latest else None,
                elapsed_from_last_equal_backup_to_first_same_layout_change_seconds=elapsed,
                same_layout_differences=[row for _, row in differences],
                timestamp_source='host metadata file mtime',
                writer_attribution_verified=False, device_access=False, authorizes_boot=False)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archive_root', type=Path)
    parser.add_argument('--reference-primary', type=Path, required=True)
    parser.add_argument('--reference-backup', type=Path, required=True)
    args = parser.parse_args()
    try:
        data = audit(args.archive_root, args.reference_primary, args.reference_backup)
    except (ValueError, OSError, subprocess.SubprocessError) as error:
        parser.exit(1, f'{error}\n')
    print(json.dumps(data, indent=2))


if __name__ == '__main__':
    main()
