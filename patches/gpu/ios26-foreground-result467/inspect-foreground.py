#!/usr/bin/env python3
"""Read the fixed foreground service outcomes from the same-boot CDC wire."""
from pathlib import Path
import runpy

PREVIOUS = runpy.run_path(str(Path(__file__).resolve().parents[1]
                               / 'ios26-registry-container461/inspect-container.py'))
FIELD = PREVIOUS['FIELD']
REASONS = {
    33: 'foreground_service_framework_unavailable',
    34: 'foreground_service_unavailable',
    35: 'foreground_service_timeout',
    36: 'foreground_service_refused',
    37: 'foreground_service_reports_locked',
    38: 'foreground_service_process_missing',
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
                raise ValueError('Foreground result without activation')
            rows[index] = row[:match.start(2)] + b'0' + row[match.end(2):]
    report, stripped = PREVIOUS['inspect'](b'\r\n'.join(rows), tag)
    if terminal in REASONS:
        report['opener_result'] = REASONS[terminal]
    return report, stripped
