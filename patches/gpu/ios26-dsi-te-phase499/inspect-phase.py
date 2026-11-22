#!/usr/bin/env python3
"""Bind the K80 TE counter observations to the same DSI busy archive."""
import re

FIELD = b',te499='
RECORD = re.compile(rb',te499=([0-9a-f]{1,4}(?:/[0-9a-f]{1,4}){4})(?=,|\r\n)')
NAMES = ('unavailable', 'advance_seen_at_busy', 'advance_seen_after_busy', 'unchanged', 'ambiguous')


def inspect(raw, tag):
    if len(raw) > 119808 or not re.fullmatch(r'[0-9a-f]{32}', tag):
        raise ValueError('Invalid TE phase input')
    prefix = b'K80 GPU PROGRESS ' + tag.encode() + b' seq='
    token, copies = None, 0
    rows = raw.splitlines(keepends=True)
    for i, row in enumerate(rows):
        if FIELD not in row:
            continue
        found = RECORD.search(row)
        if (not found or row.count(FIELD) != 1 or not row.startswith(prefix)
                or not row.endswith(b'\r\n') or len(row) > 3072 or b',db498=' not in row):
            raise ValueError('TE phase lacks the same-row DSI busy measurement')
        if token is not None and token != found[1]:
            raise ValueError('TE phase changed after publication')
        token = found[1]
        rows[i] = row[:found.start()] + row[found.end():]
        copies += 1
    if token is None:
        return None, raw
    return dict(zip(NAMES, (int(word, 16) for word in token.split(b'/')), strict=True),
                copies=copies), b''.join(rows)


def bind(phase, busy):
    if phase is None or sum(phase[name] for name in NAMES) != busy['busy_observed_count']:
        raise ValueError('TE phase classifications disagree with the busy population')
    return dict(phase, busy_observed_count=busy['busy_observed_count'])
