#!/usr/bin/env python3
"""Decode the optional QSEED first-fault record from a build-tagged CDC stream."""

import re


PREFIX = b',qd477='
FIELD = re.compile(rb',qd477=([0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){6})(?=,|$)')
STAGES = ('none', 'lease', 'scale_write', 'register_read', 'readback_before_ctl',
          'readback_after_ctl', 'controller_write')
CTL_WRITES = (0x5014, 0x7014, 0x16018, 0x1601c)


def inspect(raw, tag):
    progress = b'K80 GPU PROGRESS ' + tag.encode('ascii') + b' '
    rows = raw.split(b'\r\n')
    copies = 0
    record = None
    for index, row in enumerate(rows[:-1]):
        if not row.startswith(progress):
            break
        if PREFIX not in row:
            continue
        fields = FIELD.search(row)
        if row.count(PREFIX) != 1 or not fields or len(row) + 2 > 3072:
            raise ValueError('Malformed QSEED first fault')
        values = tuple(int(part, 16) for part in fields[1].split(b'/'))
        if record is not None and record != values:
            raise ValueError('QSEED first fault changed after publication')
        record = values
        copies += 1
        rows[index] = row[:fields.start()] + row[fields.end():]
    if record is None:
        return dict(copies=0, failure='unavailable'), raw
    direction, stage, offset, expected, actual, controller, stores = record
    if (direction > 2 or stage >= len(STAGES) or controller > 4 or stores > 48 or
            (stage in (0, 1) and any((offset, expected, actual))) or
            (stage in (2, 3, 4, 5) and (offset & 3 or not 0x5000 <= offset < 0x8000)) or
            (stage in (4, 5) and (stores != 48 or expected == actual or controller != (0 if stage == 4 else 4))) or
            (stage == 6 and (offset not in CTL_WRITES or stores != 48))):
        raise ValueError('QSEED first-fault values contradict the controller sequence')
    return dict(copies=copies, direction=direction, failure=STAGES[stage],
                offset=offset, expected=expected, observed=actual,
                completed_ctl_writes=controller, completed_scale_writes=stores), b'\r\n'.join(rows)
