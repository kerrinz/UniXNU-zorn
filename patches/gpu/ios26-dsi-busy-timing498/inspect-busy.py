#!/usr/bin/env python3
"""Read the command-mode DSI busy interval from a restored K80 session."""
import re

FIELD = b',db498='
RECORD = re.compile(rb',db498=([0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){5})(?=,|\r\n)')
NAMES = ('start_us', 'count', 'busy_observed_count', 'read_failure_count',
         'program_to_busy_observed_us', 'busy_observed_to_dsi_done_us')


def inspect(raw, tag):
    if len(raw) > 119808 or not re.fullmatch(r'[0-9a-f]{32}', tag):
        raise ValueError('Invalid manual DSI busy input')
    prefix = b'K80 GPU PROGRESS ' + tag.encode() + b' seq='
    token, copies = None, 0
    rows = raw.splitlines(keepends=True)
    for index, row in enumerate(rows):
        if FIELD not in row:
            continue
        record = RECORD.search(row)
        if (not record or row.count(FIELD) != 1 or not row.startswith(prefix)
                or not row.endswith(b'\r\n') or len(row) > 3072 or b',dl493=' not in row):
            raise ValueError('DSI busy timing lacks its same-row link interval')
        if token is not None and token != record[1]:
            raise ValueError('Published DSI busy timing changed')
        token = record[1]
        rows[index] = row[:record.start()] + row[record.end():]
        copies += 1
    if token is None:
        return None, raw
    values = [int(word, 16) for word in token.split(b'/')]
    start, count, observed, failed, before, after = values
    if (not start or not 1 <= count <= 1536 or observed + failed > count
            or before + after > observed * 50000):
        raise ValueError('Impossible DSI busy sample population')
    return dict(zip(NAMES, values, strict=True), copies=copies), b''.join(rows)


def bind(record, link):
    if record is None or (record['start_us'], record['count']) != (link['start_us'], link['count']):
        raise ValueError('DSI busy samples do not match the confirmed link interval')
    before, after = (record[field] for field in NAMES[-2:])
    count = record['busy_observed_count']
    if before + after > link['program_to_dsi_done_us']:
        raise ValueError('Observed busy samples exceed the full DSI elapsed time')
    return dict(record, unobserved_count=record['count'] - count - record['read_failure_count'],
                means_us={name: record[name] / count if count else None for name in NAMES[-2:]})
