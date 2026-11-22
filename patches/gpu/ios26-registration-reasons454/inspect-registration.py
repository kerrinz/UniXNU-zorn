#!/usr/bin/env python3
"""Extend the v449 wire decoder with the guarded registrar exit statuses."""
from pathlib import Path
import re
import runpy

STAGES = runpy.run_path(str(Path(__file__).resolve().parents[1] /
                            'ios26-screen-probe-stages449/inspect-stages.py'))
FIELD = re.compile(rb',sp449=([0-9a-f]{1,3})/[0-9a-f]{1,3}/([0-9a-f]{1,2})/[0-7](?=,|$)')
REASONS = (
    'registry_url_conflict', 'registry_bundle_unverified', 'registry_mount_unverified',
    'registry_rebuild_unavailable', 'registry_rebuild_refused', 'registry_lookup_after_rebuild_failed',
)


def inspect(raw, tag):
    if len(raw) > 529408:
        raise ValueError('CDC bound exceeded')
    terminal = 0
    rows = raw.split(b'\r\n')
    for index, row in enumerate(rows[:-1]):
        if not row.startswith(STAGES['BASE']['LINE']):
            break
        match = FIELD.search(row)
        if not match or row.count(b',sp449=') != 1:
            raise ValueError('Expected one complete launch field')
        result = int(match[2], 16)
        if result > 12 + len(REASONS) or (terminal and result != terminal):
            raise ValueError('Registrar exit status invalid or changed')
        terminal = result
        if result > 12:
            if not int(match[1], 16) & 1:
                raise ValueError('Registrar result without activation')
            rows[index] = row[:match.start(2)] + b'0' + row[match.end(2):]
    report, stripped = STAGES['inspect'](b'\r\n'.join(rows), tag)
    if terminal > 12:
        report['opener_result'] = REASONS[terminal - 13]
    return report, stripped
