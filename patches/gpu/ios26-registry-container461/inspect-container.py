#!/usr/bin/env python3
"""Extend the attested ScreenProbe wire with container preparation failures."""
from pathlib import Path
import runpy

DIR = Path(__file__).resolve().parent
PREVIOUS = runpy.run_path(str(DIR.with_name('ios26-registry-dictionary459') / 'inspect-dictionary.py'))
FIELD = PREVIOUS['PREVIOUS']['FIELD']
REASONS = {
    25: 'registry_container_framework_unavailable',
    26: 'registry_container_allocator_unavailable',
    27: 'registry_container_allocation_failed',
    28: 'registry_container_url_invalid',
    29: 'registry_container_path_mismatch',
    30: 'registry_container_filesystem_unverified',
    31: 'registry_container_namespace_missing',
    32: 'registry_container_access_denied',
}


def inspect(raw, tag):
    if len(raw) > 529408:
        raise ValueError('CDC bound exceeded')
    rows = raw.split(b'\r\n')
    terminal = 0
    for index, row in enumerate(rows[:-1]):
        if not row.startswith(b'K80 GPU PROGRESS '):
            break
        match = FIELD.search(row)
        if not match or row.count(b',sp449=') != 1:
            raise ValueError('Expected one complete launch field')
        result = int(match[2], 16)
        if result > max(REASONS) or (terminal and result != terminal):
            raise ValueError('Launcher result invalid or changed')
        terminal = result
        if result in REASONS:
            if not int(match[1], 16) & 1:
                raise ValueError('Container result without activation')
            rows[index] = row[:match.start(2)] + b'0' + row[match.end(2):]
    report, stripped = PREVIOUS['inspect'](b'\r\n'.join(rows), tag)
    if terminal in REASONS:
        report['opener_result'] = REASONS[terminal]
    return report, stripped
