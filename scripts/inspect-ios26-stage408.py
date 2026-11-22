#!/usr/bin/env python3
"""Verify and report v408 staged-source counters from an exact boot's CDC log."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import runpy

from inspect_ios26_early_dsi381 import inspect as early_inspect
from inspect_ios26_gpu_progress236 import WIRE_LIMIT


HERE = Path(__file__).resolve().parent
FIELD = b',st408='
CAPACITY = 12 * 1024 * 1024


def decode(token, session):
    if not re.fullmatch(rb'[0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){4}(?:/[0-9a-f]{1,16}){5}', token):
        raise ValueError('Staged-source summary syntax differs')
    start, requested, capacity, copied, staged, size, copy_us, copy_max, staged_us, direct_us = (
        int(word, 16) for word in token.split(b'/'))
    direct = session['completed'] - staged
    window = session['stop_us'] - session['start_us']
    if (start != session['start_us'] or requested not in (0, 1) or capacity not in (0, CAPACITY)
            or (capacity and not requested) or copied > session['attempts'] + 1
            or not 0 <= staged <= copied or direct < 0
            or not 0 <= size <= capacity * copied or bool(size) != bool(copied)
            or not 0 <= copy_max <= copy_us <= window or copy_us > copy_max * copied
            or (not staged and staged_us) or (not direct and direct_us) or staged_us + direct_us > window):
        raise ValueError('Staged-source counters and sustained scanout window differ')
    return dict(start_us=start, requested=bool(requested), buffer_bytes=capacity, snapshots=copied,
                staged_DSI_completions=staged, direct_DSI_completions=direct,
                bytes_copied=size, copy_total_us=copy_us, copy_max_us=copy_max,
                staged_draw_total_us=staged_us, direct_draw_total_us=direct_us,
                mean_snapshot_us=copy_us/copied if copied else None,
                mean_staged_draw_us=staged_us/staged if staged else None,
                mean_direct_draw_us=direct_us/direct if direct else None)


def inspect(raw, tag, expected_te=1):
    if len(raw) > WIRE_LIMIT:
        raise ValueError('CDC data exceeds the archive bound')
    parent = runpy.run_path(str(HERE/'inspect-ios26-sustained-scanout.py'))
    prefix = early_inspect(raw, tag, expected_te)
    parts = raw.split(b'\r\n', prefix['progress_frames'])
    copies, token = 0, None
    for index in range(prefix['progress_frames']):
        head, marker, tail = parts[index].partition(FIELD)
        if not marker:
            continue
        if index < 3 or parent['FIELD'] not in head or FIELD in tail:
            raise ValueError('Staged-source summary lacks its same-line sustained session or appears twice')
        if token is not None and token != tail:
            raise ValueError('Staged-source summary changed after publication')
        token = tail
        copies += 1
        parts[index] = head
    normalized = b'\r\n'.join(parts)
    report, _ = parent['inspect'](normalized, tag, expected_te)
    session = report['sustained_summary']
    report.update(stage_summary=decode(token, session) if token is not None else None,
                  stage_summary_copies=copies, raw_sha256=hashlib.sha256(raw).hexdigest())
    return report, normalized


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('--boot-tag', required=True)
    parser.add_argument('--cadence', type=int, choices=(1, 2), default=1)
    parser.add_argument('--require-stage', action='store_true', help='reject a capture without the v408 summary')
    parser.add_argument('--legacy-cdc', type=Path, help='write the stream with just the v408 suffix removed')
    args = parser.parse_args()
    try:
        with args.capture.open('rb') as stream:
            raw = stream.read(WIRE_LIMIT+1)
        report, normalized = inspect(raw, args.boot_tag, args.cadence)
        if args.require_stage and report['stage_summary'] is None:
            raise ValueError('Staged-source summary unavailable in this capture')
        if args.legacy_cdc:
            with args.legacy_cdc.open('xb') as stream:
                stream.write(normalized)
    except (OSError, TypeError, ValueError, KeyError) as error:
        parser.exit(1, f'{error}\n')
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
