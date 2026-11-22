#!/usr/bin/env python3
"""Bind post-refresh buffer copies to the same hardware counter interval."""
import re

FIELD = re.compile(rb',af500=([0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){4})(?=,|\r\n)')


def inspect(raw, tag):
    if len(raw) > 119808 or not re.fullmatch('[0-9a-f]{32}', tag):
        raise ValueError('Invalid ordinary copy archive')
    prefix = b'K80 GPU PROGRESS ' + tag.encode() + b' seq='
    rows, record, copies = raw.splitlines(keepends=True), None, 0
    for index, row in enumerate(rows):
        if b',af500=' not in row:
            continue
        match = FIELD.search(row)
        if (not match or row.count(b',af500=') != 1 or not row.startswith(prefix)
                or not row.endswith(b'\r\n') or len(row) > 3072 or b',au479=' not in row):
            raise ValueError('Ordinary copy observation lacks its hardware sample')
        current = tuple(int(word, 16) for word in match[1].split(b'/'))
        if record is not None and current != record:
            raise ValueError('Published ordinary copy observation changed')
        record = current
        rows[index] = row[:match.start()] + row[match.end():]
        copies += 1
    if record is None:
        return None, raw
    start, end, before, after, tear = record
    if not 0 < start < end < 300_000_000 or not 990_000 <= end - start <= 1_500_000 or tear > 0xffff:
        raise ValueError('Ordinary copy time or TE count is invalid')
    return dict(start_us=start, stop_us=end, copied_before=before, copied_after=after,
                copied_delta=after-before if 0 < before <= after else None,
                tear_frame_delta=tear, copies=copies), b''.join(rows)


def bind(sample, hardware):
    if sample is None:
        raise ValueError('Missing ordinary copy sample')
    if not hardware or any(sample[key] != hardware[key] for key in ('start_us','stop_us','copies')):
        raise ValueError('Ordinary copies and hardware counters cover different intervals')
    return dict(sample, interface_delta=hardware['interface_delta'], mdp_delta=hardware['mdp_delta'])
