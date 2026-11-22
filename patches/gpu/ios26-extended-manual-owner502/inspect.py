#!/usr/bin/env python3
"""Bind the longer K80 manual-owner window to its serial observations."""
import base64
from pathlib import Path
import re
import runpy

DURATION_US = 72_000_000
SECONDS = DURATION_US // 1_000_000 + 1
LEGACY = Path(__file__).resolve().parents[1] / 'ios26-extended-manual-scanout485'
bind = runpy.run_path(LEGACY / 'inspect-seconds.py')['bind']
AUTO = runpy.run_path(LEGACY / 'inspect-auto.py')['FIELD']
CADENCE = re.compile(rb',pc502=([A-Za-z0-9+/]{195}=)(?=,|$)')


def inspect(raw, tag):
    if len(raw) > 119808 or not re.fullmatch('[0-9a-f]{32}', tag):
        raise ValueError('Invalid display archive or boot identity')
    prefix = b'K80 GPU PROGRESS ' + tag.encode() + b' seq='
    rows = raw.split(b'\r\n')
    restored = bins = None
    restored_copies = bin_copies = 0
    for index, row in enumerate(rows[:-1]):
        if not row.startswith(b'K80 GPU PROGRESS '):
            break
        if index >= 30 or len(row) > 3070 or not row.startswith(prefix + str(index).encode() + b','):
            raise ValueError('Unexpected display progress row')
        for key, field in ((b',au479=', AUTO), (b',pc502=', CADENCE)):
            if key not in row:
                continue
            match = field.search(row)
            if not match or row.count(key) != 1:
                raise ValueError('Duplicate or invalid display field')
            if key == b',au479=':
                words = tuple(int(word, 16) for word in match[1].split(b'/'))
                if restored is not None and restored != words:
                    raise ValueError('Restored display sample changed')
                restored = words
                restored_copies += 1
            else:
                if b',ls400=' not in row or b',rgb453=' not in row or (bins is not None and bins != match[1]):
                    raise ValueError('Cadence bins changed or lack matching display summaries')
                bins = match[1]
                bin_copies += 1
            row = row[:match.start()] + row[match.end():]
        rows[index] = row
    if restored is not None:
        window, config, start, stop, intf, mdp, te = restored
        if (window != DURATION_US or config != 0x8000003c or not 0 < start < stop < 300_000_000
                or not 990_000 <= stop - start <= 1_500_000):
            raise ValueError('Unexpected restored display mode or interval')
        restored = dict(config=config, start_us=start, stop_us=stop, interface_delta=intf,
                        mdp_delta=mdp, tear_read_delta=te, copies=restored_copies)
    if bins is not None:
        packed = base64.b64decode(bins, validate=True)
        if len(packed) != SECONDS * 2 or base64.b64encode(packed) != bins:
            raise ValueError('Unexpected cadence wire length')
        bins = list(zip(packed[::2], packed[1::2], strict=True))
        if any(changed > completed for completed, changed in bins):
            raise ValueError('RGB changes exceed completed transfers')
    return restored, dict(bins=bins, copies=bin_copies), b'\r\n'.join(rows)


def check_window(sustained, restored):
    if sustained is None:
        if restored is not None:
            raise ValueError('Missing manual display window')
        return
    length = sustained['stop_us'] - sustained['start_us']
    if not 0 < length <= DURATION_US + 200_000:
        raise ValueError('Manual display exceeded its bounded restore window')
    if sustained['result'] == 'restored' and not sustained['attempt_limit_reached'] and length < DURATION_US - 2:
        raise ValueError('Manual display restored before its planned endpoint')
    if restored is not None and (sustained['result'] != 'restored' or restored['start_us'] < sustained['stop_us']):
        raise ValueError('Restored display counters precede a verified handoff')
    sustained['nominal_duration_us'] = DURATION_US
