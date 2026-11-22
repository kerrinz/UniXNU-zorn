#!/usr/bin/env python3
"""Read the v447 root-overlay state and preserve the prior CDC wire format."""

import re

LINE = b'K80 GPU PROGRESS '
FIELD = re.compile(rb',ro447=([0-3])(?=,|$)')
WIRE_LIMIT = 529408
STATE = ('unavailable', 'all_preimages_checked', 'replacement_read', 'refused')


def inspect(raw, boot_tag):
    if len(raw) > WIRE_LIMIT or not re.fullmatch(r'[a-f0-9]{32}', boot_tag):
        raise ValueError('Invalid CDC identity or size')
    prefix = LINE + boot_tag.encode('ascii') + b' seq='
    lines = raw.split(b'\r\n')
    statuses = []
    for index, row in enumerate(lines[:-1]):
        if not row.startswith(LINE):
            break
        if not row.startswith(prefix + str(index).encode() + b',') or index >= 30 or len(row) > 3070:
            raise ValueError('CDC progress envelope differs')
        fields = list(FIELD.finditer(row))
        if len(fields) != 1 or row.count(b',ro447=') != 1:
            raise ValueError('Expected one complete root overlay field')
        field = fields[0]
        step = int(field[1])
        if statuses and step < statuses[-1]:
            raise ValueError('Root overlay state regressed')
        statuses.append(step)
        lines[index] = row[:field.start()] + row[field.end():]
    return dict(boot_tag=boot_tag, frames=len(statuses),
                state=STATE[statuses[-1]] if statuses else None,
                observed_replacement_read=2 in statuses,
                refused=3 in statuses), b'\r\n'.join(lines)
