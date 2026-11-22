#!/usr/bin/env python3
"""Read same-boot desktop material diagnostics from CRC-verified CDC journal bytes."""
import argparse
from hashlib import file_digest
import json
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'scripts'))
from inspect_ios26_gpu_journal248 import decode_journal, inspect_journal
from inspect_ios26_scalar_timing287 import HEADER, inspect as inspect_scalar


def inspect(verified, timing_session):
    capture = json.loads(verified.read_text())
    cdc = capture['cdc_raw']
    path = Path(cdc['path'])
    with path.open('rb') as stream:
        if file_digest(stream, 'sha256').hexdigest() != cdc['sha256']:
            raise ValueError('CDC capture differs from the verified boot')
    serial = path.read_bytes()
    prefix = b'K80 GPU PROGRESS ' + capture['boot_tag'].encode('ascii') + b' seq='
    rows = re.findall(re.escape(prefix) + rb'[^\r\n]*\r\n', serial)
    if len(rows) != capture['cdc']['progress_frames']:
        raise ValueError('Progress row count differs from the verified boot')
    records = []
    identity_matches = 0
    for row in rows:
        fields = dict(field.split(b'=', 1) for field in row.rstrip(b'\r\n').split(b',')[1:] if b'=' in field)
        if b'jl' not in fields or b'jb' not in fields or b'mp' not in fields:
            raise ValueError('Missing desktop journal or identity record')
        record, blob = decode_journal(fields[b'jl'], fields[b'jb'])
        native_unique, native_pid = fields[b'au'].split(b'/')[:2]
        stderr_unique, stderr_pid = fields[b'mp'].split(b'/')[:2]
        native = int(native_unique, 16), int(native_pid)
        stderr = int(stderr_unique, 16), int(stderr_pid)
        if record['available']:
            journal = record['unique'], record['pid']
            if stderr[0] and journal != stderr:
                raise ValueError('The desktop stderr owner differs from the journal')
            if native[0] and journal != native:
                raise ValueError('The native client owner differs from the desktop journal')
            identity_matches += journal == native == stderr
        records.append((record, blob))
    journal, data = inspect_journal(records)
    verified_size = max((row['published'] for row, _ in records
                         if row['available'] and row['published'] <= len(data)), default=0)
    scalar = inspect_scalar(data[:verified_size], timing_session)
    material = []
    for sample in scalar['reports']:
        for row in sample['other_rows']:
            match = re.fullmatch(r'GMb s2d (\d+)/(\d+)/(\d+)/(\d+) in (\d+)/(\d+)/(\d+)/(\d+)', row)
            if match:
                material.append(dict(uptime_us=sample['uptime_us'], counters=list(map(int, match.groups()))))
    # A complete counter row may be available in a truncated scalar table.
    # Keep it distinct from the whole published prefixes whose CRC matched.
    partial_rows = []
    for header in HEADER.finditer(data):
        tag, index, uptime, length = header.groups()
        if tag.decode() != timing_session or index != b'1' or not 0 < int(length) < 6144:
            continue
        end = header.end() + int(length)
        if end <= verified_size:
            continue
        block = data[header.end():end]
        for match in re.finditer(rb'(?m)^GMb s2d (\d+)/(\d+)/(\d+)/(\d+) in (\d+)/(\d+)/(\d+)/(\d+)\n', block):
            partial_rows.append(dict(uptime_us=int(uptime), counters=list(map(int, match.groups())),
                                     whole_published_prefix_crc_verified=False))
    return dict(boot_tag=capture['boot_tag'], journal_bytes=journal['received_bytes'],
                journal_sha256=journal['sha256'], verified_bytes=verified_size,
                matching_journal_and_native_identity_rows=identity_matches,
                last_journal_snapshot=journal['last'], material_rows=material,
                material_rows_from_unverified_suffix=partial_rows, scalar=scalar,
                optical_Dock_blur_proven=False)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('verified', type=Path)
    parser.add_argument('timing_session')
    args = parser.parse_args()
    print(json.dumps(inspect(args.verified, args.timing_session), indent=2))
