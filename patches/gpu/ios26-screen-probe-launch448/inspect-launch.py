#!/usr/bin/env python3
"""Read the v448 ScreenProbe launcher events and strip their CDC envelope."""

import re

LINE = b'K80 GPU PROGRESS '
FIELD = re.compile(rb',sp448=([0-9a-f]{1,2})/([0-9a-f]{1,2})/([0-9a-f])(?=,|$)')
NAMES = ('exec_seen', 'exec_succeeded', 'exec_failed', 'plan_waiting', 'plan_delivered', 'plan_copy_failed')
RESULTS = (
    None, 'foreground_request_accepted', 'wrong_uid', 'clock_unavailable',
    'plan_too_late_or_invalid', 'plan_read_failed', 'plan_timeout', 'launch_services_unavailable',
    'bundle_lookup_unavailable', 'bundle_registration_mismatch', 'foreground_request_unavailable',
    'foreground_request_refused', 'launch_services_exception',
)


def inspect(raw, boot_tag):
    if len(raw) > 529408 or not re.fullmatch(r'[a-f0-9]{32}', boot_tag):
        raise ValueError('Invalid CDC size or boot identity')
    prefix = LINE + boot_tag.encode('ascii') + b' seq='
    lines = raw.split(b'\r\n')
    opener = application = terminal = frames = 0
    for index, row in enumerate(lines[:-1]):
        if not row.startswith(LINE):
            break
        if index >= 30 or len(row) > 3070 or not row.startswith(prefix + str(index).encode() + b','):
            raise ValueError('Unexpected progress envelope')
        matches = list(FIELD.finditer(row))
        if len(matches) != 1 or row.count(b',sp448=') != 1:
            raise ValueError('Expected one complete ScreenProbe field')
        field = matches[0]
        first, second, result = (int(group, 16) for group in field.groups())
        if (first > 63 or second > 63 or result >= len(RESULTS) or (terminal and result != terminal)
                or opener & ~first or application & ~second or (result and not first & 1)):
            raise ValueError('ScreenProbe telemetry regressed or exceeded its range')
        opener, application, terminal = first, second, result
        lines[index] = row[:field.start()] + row[field.end():]
        frames += 1
    def events(bits):
        return {name:bool(bits & 1 << index) for index, name in enumerate(NAMES)}
    return dict(boot_tag=boot_tag, frames=frames, opener=events(opener), application=events(application),
                opener_result=RESULTS[terminal]), b'\r\n'.join(lines)
