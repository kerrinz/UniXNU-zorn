#!/usr/bin/env python3
"""Validate and decode K80 GMU startup failure records in archived CDC."""

import argparse
import json
from pathlib import Path
import re
import runpy

from inspect_ios26_early_dsi381 import LINE_START
from inspect_ios26_ft313 import WIRE_LIMIT

SCRIPTS = Path(__file__).resolve().parent
BASE = runpy.run_path(str(SCRIPTS/'inspect-ios26-v426-recovery.py'))
FIELD = b',gs428='
STATUS = re.compile(rb'[123]/[0-9a-f]{2}(?:/[0-9a-f]{8}){6}/[0-9a-f]{16}')
REASONS = {1: 'board-start-refused', 2: 'owner-publication-timeout', 3: 'checkpoint-refused'}


def decode(raw, boot, program, schema):
    if not re.fullmatch('[0-9a-f]{32}', boot):
        raise ValueError('Invalid boot identity')
    if len(raw) > WIRE_LIMIT:
        raise ValueError('CDC archive exceeds capture limit')
    lines = raw.split(b'\r\n')
    first_failure = None
    diagnostic = None
    progress = 0
    for index, line in enumerate(lines[:-1]):
        if not line.startswith(LINE_START):
            break
        progress += 1
        base, found, suffix = line.partition(FIELD)
        if not found:
            continue
        value, comma, remainder = suffix.partition(b',')
        if FIELD in comma + remainder or not STATUS.fullmatch(value):
            raise ValueError('Malformed or duplicate GMU status')
        frame = base + comma + remainder
        if (not frame.startswith(LINE_START + boot.encode() + b' seq=')
                or not re.search(rb'(?:^|,)state=5(?=,|$)', frame)):
            raise ValueError('GMU failure status outside its boot or state')
        reason, flags, setup, inputs, preparation, phase, commanddb, streams, irq = (
            int(word, 16) for word in value.split(b'/'))
        if (flags > 63 or (flags and not flags & 1)
                or any(result and not flags & bit for bit, result in
                       ((2, setup), (8, inputs), (16, preparation), (16, phase), (32, commanddb)))):
            raise ValueError('GMU status contains unpublished values')
        current = dict(reason=REASONS[reason], board_snapshot_available=bool(flags & 1),
                       preparation_worker_returned=bool(flags & 4),
                       setup_raw=setup if flags & 2 else None,
                       input_raw=inputs if flags & 8 else None,
                       preparation_raw=preparation if flags & 16 else None,
                       phase=phase if flags & 16 else None,
                       commanddb_captured_submission_raw=commanddb if flags & 32 else None,
                       gmu_stream_activation_snapshot=streams, gmu_context_irq_snapshot=irq)
        if diagnostic is not None and current != diagnostic:
            raise ValueError('GMU terminal snapshot changed')
        if first_failure is None:
            first_failure = index
        diagnostic = current
        lines[index] = frame
    parsed = BASE['decode_serial'](b'\r\n'.join(lines), boot, program, schema)
    if parsed['progress_frames'] != progress:
        raise ValueError('GMU diagnostic framing disagrees with the existing CDC decoder')
    if diagnostic and (first_failure < 3 or parsed['worker_state'] != 5):
        raise ValueError('GMU diagnostics disagree with the terminal worker state')
    return dict(parsed, sha256=BASE['digest'](raw), bytes=len(raw), gmu_startup_failure=diagnostic,
                first_gmu_status_frame=first_failure)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('cdc', type=Path)
    parser.add_argument('--boot', required=True)
    parser.add_argument('--program', required=True)
    parser.add_argument('--schema', required=True, type=int)
    args = parser.parse_args()
    try:
        with args.cdc.open('rb') as stream:
            result = decode(stream.read(WIRE_LIMIT + 1), args.boot, args.program, args.schema)
    except (OSError, ValueError) as error:
        parser.exit(1, f'{error}\n')
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
