#!/usr/bin/env python3
"""Decode dictionary registration outcomes and preserve the older wire."""
from pathlib import Path
import runpy

PREVIOUS = runpy.run_path(str(Path(__file__).resolve().parents[1] /
                              'ios26-registration-reasons454/inspect-registration.py'))
REASONS = {
    19: 'registry_prepare_overran', 20: 'registry_lookup_overran',
    21: 'registry_bundle_request_unavailable', 22: 'registry_bundle_request_refused',
    23: 'registry_bundle_lookup_unavailable',
    24: 'registry_bundle_container_unavailable',
}


def inspect(raw, tag):
    if len(raw) > 529408:
        raise ValueError('CDC bound exceeded')
    rows = raw.split(b'\r\n')
    terminal = 0
    for index, row in enumerate(rows[:-1]):
        if not row.startswith(b'K80 GPU PROGRESS '):
            break
        match = PREVIOUS['FIELD'].search(row)
        if not match or row.count(b',sp449=') != 1:
            raise ValueError('Expected one complete launch field')
        result = int(match[2], 16)
        if result > max(REASONS) or (terminal and result != terminal):
            raise ValueError('Launcher result invalid or changed')
        terminal = result
        if result in REASONS:
            if not int(match[1], 16) & 1:
                raise ValueError('Registration result without activation')
            rows[index] = row[:match.start(2)] + b'0' + row[match.end(2):]
    report, stripped = PREVIOUS['inspect'](b'\r\n'.join(rows), tag)
    if terminal in REASONS:
        report['opener_result'] = REASONS[terminal]
    return report, stripped
