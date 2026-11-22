#!/usr/bin/env python3
"""Read a terminal K80 DSI transfer failure without dropping the original CDC evidence."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import runpy

from inspect_ios26_early_dsi381 import LINE_START
from inspect_ios26_ft313 import WIRE_LIMIT

HERE = Path(__file__).resolve().parent
FIELD = b',lo431='
WIRE = re.compile(rb'[0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){6}')
REASONS = (
    'sample-failed', 'unexpected-flush', 'clock-regressed', 'poll-gap',
    'done-without-latched-kickoff', 'autorefresh-status-unreadable', 'autorefresh-busy',
    'frame-counter-unreadable', 'lease-lost', 'completion-ack-failed', 'frame-delta-mismatch',
    'source-unreadable', 'source-mismatch', 'first-source-write', 'second-source-write', 'flush-write',
    'program-sample-failed', 'flush-not-pending', 'events-already-active', 'write-line-advanced',
)


def inspect(raw, tag, cadence=1):
    if len(raw) > WIRE_LIMIT:
        raise ValueError('CDC data exceeds the archive bound')
    rows = raw.split(b'\r\n')
    value = None
    for index, row in enumerate(rows[:-1]):
        if not row.startswith(LINE_START):
            break
        line, marker, suffix = row.partition(FIELD)
        if not marker:
            continue
        if index < 3 or b',ls400=' not in line or not WIRE.fullmatch(suffix):
            raise ValueError('DSI failure lacks a complete same-line scanout summary')
        if value is not None and value != suffix:
            raise ValueError('DSI failure changed after publication')
        value = suffix
        rows[index] = line
    normalized = b'\r\n'.join(rows)
    report, _ = runpy.run_path(str(HERE/'inspect-ios26-stage408.py'))['inspect'](normalized, tag, cadence)
    failure = None
    if value is not None:
        start, attempt, reason, max_gap, tear, dsi, frame_delta = (int(word, 16) for word in value.split(b'/'))
        session = report['sustained_summary']
        if (session is None or session['result'] != 'transfer_uncertain' or not session['retain']
                or start != session['start_us'] or attempt != session['attempts']
                or not 1 <= reason <= len(REASONS)
                or session['last_transfer'] != (10 if reason <= 13 else 9)):
            raise ValueError('DSI failure disagrees with the transfer and retained ownership')
        failure = dict(start_us=start, attempt=attempt, reason=REASONS[reason-1], max_poll_gap_us=max_gap,
                       last_tear=tear, last_dsi=dsi, frame_delta=frame_delta)
    return dict(report, raw_sha256=hashlib.sha256(raw).hexdigest(), dsi_transfer_failure=failure), normalized


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('capture', type=Path)
    parser.add_argument('--boot-tag', required=True)
    parser.add_argument('--cadence', choices=(1, 2), type=int, default=1)
    args = parser.parse_args()
    try:
        with args.capture.open('rb') as stream:
            result, _ = inspect(stream.read(WIRE_LIMIT + 1), args.boot_tag, args.cadence)
    except (OSError, TypeError, ValueError) as error:
        parser.exit(1, f'{error}\n')
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
