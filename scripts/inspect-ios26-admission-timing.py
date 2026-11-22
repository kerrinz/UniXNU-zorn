#!/usr/bin/env python3
"""Read v397 admission stamps from the bounded K80 CDC progress stream."""

import argparse
import base64
import hashlib
import json
from pathlib import Path
import struct

from inspect_ios26_early_dsi381 import FIELD as DSI_FIELD
from inspect_ios26_early_dsi381 import LINE_LIMIT, LINE_START, MAX_FLIPS, PROGRESS_LIMIT
from inspect_ios26_early_dsi381 import inspect as inspect_dsi
from inspect_ios26_gpu_progress236 import WIRE_LIMIT
from inspect_ios26_scanout_timing import latency_percentiles


FIELD = b',qa397='
EXTRA = 1 << 31
HEADER = struct.Struct('<2I')
ROW = struct.Struct('<2I')
MAX_TOKEN = 4 * ((HEADER.size + MAX_FLIPS * ROW.size + 2) // 3)
CAPTURE_PREFIX_LIMIT = PROGRESS_LIMIT * LINE_LIMIT + len(LINE_START)


def decode(token, dsi, full):
    if not token or len(token) > MAX_TOKEN:
        raise ValueError('Admission timing token length differs')
    binary = base64.b64decode(token, validate=True)
    if len(binary) < HEADER.size or base64.b64encode(binary) != token:
        raise ValueError('Admission timing binary format differs')
    start, count = HEADER.unpack_from(binary)
    if (not dsi or not start or start != dsi['start_us'] or count != dsi['completed']
            or not 0 < count <= MAX_FLIPS or len(binary) != HEADER.size + ROW.size * count):
        raise ValueError('Admission timing window differs from the DSI completion window')
    full_rows = full['live_scanout']['frames'] if full is not None else None
    records = []
    for index, ((requested, stamp), frame) in enumerate(
            zip(ROW.iter_unpack(binary[HEADER.size:]), dsi['frames'], strict=True)):
        done = frame['completed_us']
        record = {'completion_index': index, 'completed_us': done}
        if full_rows is not None:
            record['swap'] = full_rows[index]['swap']
        if requested or stamp:
            admitted, extra = stamp & (EXTRA - 1), bool(stamp & EXTRA)
            if not 0 < requested <= admitted <= done or (extra and admitted < start):
                raise ValueError('Admission timestamps differ from the board clock order')
            if full_rows is not None and requested != full_rows[index]['queued_us']:
                raise ValueError('Request timestamp differs from the full observer')
            record.update(requested_us=requested, admitted_us=admitted,
                          request_to_admitted_us=admitted - requested, used_DSI_successor_slot=extra)
        records.append(record)
    return records


def inspect(data, boot_tag, expected_te, *, full=None):
    early = inspect_dsi(data, boot_tag, expected_te, full=full)
    value = None
    copies = 0
    for line in data.split(b'\r\n', early['progress_frames'])[:early['progress_frames']]:
        if FIELD not in line:
            continue
        if line.count(FIELD) != 1 or DSI_FIELD not in line or line.index(FIELD) <= line.index(DSI_FIELD):
            raise ValueError('Expected one admission field after its DSI field')
        token = line.partition(FIELD)[2]
        if value is not None and token != value:
            raise ValueError('Admission timing changed after publication')
        value = token
        copies += 1
    result = dict(boot_tag=boot_tag, copies_received=copies, records=None, physical_screen_fps=None,
                  progress_frames=early['progress_frames'],
                  full_scanout_cross_checked=early['full_scanout_cross_checked'])
    if value is None:
        return result
    rows = decode(value, early['early_DSI'], full)
    timed = [row for row in rows if 'admitted_us' in row]
    within = [row for row in timed if row['completed_us'] <= early['early_DSI']['stop_us']]
    result.update(records=rows, missing_stamps=len(rows) - len(timed),
                  within_observation=dict(timed=len(within), used_DSI_successor_slot=sum(
                      row['used_DSI_successor_slot'] for row in within),
                      request_to_admitted=latency_percentiles([row['request_to_admitted_us'] for row in within])))
    return result


def without_admission(data, progress_frames):
    """Remove the validated extension from the progress prefix only."""
    records = data.split(b'\r\n', progress_frames)
    return b'\r\n'.join([line.partition(FIELD)[0] for line in records[:progress_frames]]
                        + records[progress_frames:])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('--boot-tag', required=True)
    parser.add_argument('--te', type=int, choices=(1, 2), required=True)
    parser.add_argument('--full-analysis', type=Path)
    parser.add_argument('--legacy-cdc', type=Path, help='write a separate capture for older decoders')
    args = parser.parse_args()
    try:
        with args.capture.open('rb') as f:
            raw = f.read(WIRE_LIMIT + 1 if args.legacy_cdc else CAPTURE_PREFIX_LIMIT)
        if args.legacy_cdc and len(raw) > WIRE_LIMIT:
            raise ValueError('CDC data exceeds the archived stream bound')
        full = json.loads(args.full_analysis.read_text()) if args.full_analysis else None
        report = inspect(raw[:CAPTURE_PREFIX_LIMIT], args.boot_tag, args.te, full=full)
        if args.legacy_cdc:
            clean = without_admission(raw, report['progress_frames'])
            with args.legacy_cdc.open('xb') as output:
                output.write(clean)
            report['legacy_capture_sha256'] = hashlib.sha256(clean).hexdigest()
    except (ValueError, OSError, TypeError, KeyError) as error:
        parser.exit(1, f'{error}\n')
    report['capture_prefix_sha256'] = hashlib.sha256(raw[:CAPTURE_PREFIX_LIMIT]).hexdigest()
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
