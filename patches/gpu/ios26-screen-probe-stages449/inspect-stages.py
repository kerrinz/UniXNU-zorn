#!/usr/bin/env python3
"""Decode the v449 execution and display checkpoints from a K80 CDC capture."""

import re
import runpy
from pathlib import Path

BASE = runpy.run_path(str(Path(__file__).resolve().parents[1] /
                          'ios26-screen-probe-launch448/inspect-launch.py'))
FIELD = re.compile(rb',sp449=([0-9a-f]{1,3})/([0-9a-f]{1,3})/([0-9a-f])/([0-7])(?=,|$)')
EXEC_STAGES = ('signature_checking', 'signature_passed', 'signature_failed', 'thread_released')
DISPLAY_STAGES = (
    'not_reached', 'waiting_for_ready', 'display_ready', 'plan_eligible', 'plan_published',
    'window_timely', 'publication_live', 'window_admitted',
)


def inspect(raw, boot_tag):
    if len(raw) > 529408:
        raise ValueError('Invalid CDC size')
    base_lines, stripped = [], []
    previous = (0, 0, 0)
    lines = raw.split(b'\r\n')
    for index, row in enumerate(lines[:-1]):
        if not row.startswith(BASE['LINE']):
            break
        fields = list(FIELD.finditer(row))
        if len(fields) != 1 or row.count(b',sp449=') != 1 or b',sp448=' in row:
            raise ValueError('Expected one complete v449 field')
        field = fields[0]
        opener, app, result, display = (int(group, 16) for group in field.groups())
        old_opener, old_app, old_display = previous
        if opener > 1023 or app > 1023 or old_opener & ~opener or old_app & ~app or display < old_display:
            raise ValueError('ScreenProbe stage telemetry regressed or exceeded its range')
        previous = (opener, app, display)
        before, after = row[:field.start()], row[field.end():]
        stripped.append(before + after)
        base_lines.append(before + f',sp448={opener & 63:x}/{app & 63:x}/{result:x}'.encode() + after)
    tail = lines[len(base_lines):]
    report, _ = BASE['inspect'](b'\r\n'.join(base_lines + tail), boot_tag)
    opener, app, display = previous
    for role, bits in [('opener', opener), ('application', app)]:
        report[role].update({name: bool(bits & 1 << (6 + i)) for i, name in enumerate(EXEC_STAGES)})
    report['display_stage'] = DISPLAY_STAGES[display]
    return report, b'\r\n'.join(stripped + tail)
