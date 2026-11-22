#!/usr/bin/env python3
"""Decode and strip the current boot's one-shot QSEED transfer record."""

import re


PREFIX = b',qs476='
FIELD = re.compile(rb',qs476=([0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){5})(?=,|$)')
STATUS = ('not_run', 'snapshot_unavailable', 'preprogram_refused', 'transfer_uncertain', 'restored')


def inspect(raw, tag):
    prefix = b'K80 GPU PROGRESS ' + tag.encode('ascii') + b' '
    rows = raw.split(b'\r\n')
    copies = 0
    summary = None
    for index, row in enumerate(rows[:-1]):
        if not row.startswith(prefix):
            break
        if PREFIX not in row:
            continue
        match = FIELD.search(row)
        if not match or row.count(PREFIX) != 1 or len(row) + 2 > 3072:
            raise ValueError('Invalid QSEED record')
        current = tuple(int(field, 16) for field in match[1].split(b'/'))
        if summary is not None and current != summary:
            raise ValueError('Conflicting QSEED records')
        summary = current
        copies += 1
        rows[index] = row[:match.start()] + row[match.end():]
    if summary is None:
        return dict(state='unavailable', copies=0), raw
    state, retain, forward, reverse, forward_us, reverse_us = summary
    if (not 0 < state < len(STATUS) or retain != int(state == 3) or
            max(forward, reverse) > 12 or (state == 1 and any(summary[1:])) or
            (state == 2 and any((reverse, forward_us, reverse_us))) or
            any((value == 12) != bool(duration) for value, duration in ((forward, forward_us), (reverse, reverse_us))) or
            (state == 4 and (forward, reverse) != (12, 12))):
        raise ValueError('Inconsistent QSEED completion and restoration')
    return dict(state=STATUS[state], copies=copies, retain=bool(retain),
                forward=forward, reverse=reverse, forward_us=forward_us,
                reverse_us=reverse_us), b'\r\n'.join(rows)
