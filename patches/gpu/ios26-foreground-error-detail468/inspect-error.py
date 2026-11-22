#!/usr/bin/env python3
"""Bind sanitized Foundation error details to the same foreground rejection."""
from pathlib import Path
import re
import runpy

PREVIOUS = runpy.run_path(str(Path(__file__).resolve().parents[1] /
                              'ios26-foreground-result467/inspect-foreground.py'))
DOMAIN = rb'([A-Za-z0-9_.-]{1,48})'
CODE = rb'([0-9a-f]{16})'
DETAIL = re.compile(rb',fbr468=' + b'/'.join((DOMAIN, CODE, DOMAIN, CODE)) + rb'(?=,|$)')


def inspect(raw, tag):
    if len(raw) > 529408:
        raise ValueError('CDC bound exceeded')
    rows = raw.split(b'\r\n')
    expected = None
    copies = 0
    for i, row in enumerate(rows[:-1]):
        if not row.startswith(b'K80 GPU PROGRESS '):
            break
        if b',fbr468=' not in row:
            continue
        detail = DETAIL.search(row)
        launch = PREVIOUS['FIELD'].search(row)
        if (not detail or not launch or row.count(b',fbr468=') != 1 or
                int(launch[2], 16) not in (36, 37)):
            raise ValueError('Expected one strict error detail paired with a rejected foreground request')
        if expected is not None and expected != detail.groups():
            raise ValueError('Published foreground error differs between copies')
        expected = detail.groups()
        rows[i] = row[:detail.start()] + row[detail.end():]
        copies += 1
    report, stripped = PREVIOUS['inspect'](b'\r\n'.join(rows), tag)
    if expected is not None:
        domain, code, nested_domain, nested_code = expected
        def entry(name, word):
            return dict(domain=None if name == b'-' else name.decode('ascii'),
                        code=int.from_bytes(bytes.fromhex(word.decode('ascii')), 'big', signed=True))
        report['foreground_error'] = dict(error=entry(domain, code),
                                          underlying=entry(nested_domain, nested_code), copies=copies)
    return report, stripped
