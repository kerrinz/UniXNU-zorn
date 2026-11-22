#!/usr/bin/env python3
"""Validate the K80 manual display-link timing against the same run's DSI summary."""
import re

TAG = re.compile(r'[0-9a-f]{32}')
FIELD = b',dl493='
RECORD = re.compile(rb',dl493=([0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){5})(?=,|\r\n)')
NAMES = ('start_us', 'count', 'program_to_latch_us', 'program_to_ctl_done_us', 'program_to_dsi_done_us', 'dsi_done_to_retire_us')


def inspect(raw, tag):
    if len(raw) > 119808 or not TAG.fullmatch(tag):
        raise ValueError('Display link trace input is out of bounds')
    prefix = b'K80 GPU PROGRESS ' + tag.encode() + b' seq='
    token, copies = None, 0
    rows = raw.splitlines(keepends=True)
    for index, row in enumerate(rows):
        if FIELD not in row:
            continue
        record = RECORD.search(row)
        if (not record or row.count(FIELD) != 1 or not row.startswith(prefix) or not row.endswith(b'\r\n')
                or len(row) > 3072 or b',ls400=' not in row or b',tm462=' not in row):
            raise ValueError('Display link timing is not attached to its manual transfer')
        if token is not None and token != record[1]:
            raise ValueError('Display link timing changed after publication')
        token = record[1]
        rows[index] = row[:record.start()] + row[record.end():]
        copies += 1
    if token is None:
        return None, raw
    values = list(map(lambda word: int(word, 16), token.split(b'/')))
    start, count, latch, ctl, dsi, tail = values
    if (not start or not 1 <= count <= 1536 or not 0 < dsi + tail <= count * 50000
            or latch > dsi + tail or ctl > dsi + tail):
        raise ValueError('Display link timing values are impossible')
    return dict(zip(NAMES, values, strict=True), copies=copies), b''.join(rows)


def bind(report, transfers):
    if report is None:
        raise ValueError('Manual link timing missing from verified serial archive')
    if (report['start_us'] != transfers['start_us'] or report['count'] != transfers['completed']
            or not transfers['restored']
            or report['program_to_dsi_done_us'] + report['dsi_done_to_retire_us'] !=
                transfers['phases']['program_to_completion']['total_us']):
        raise ValueError('Display link timing disagrees with the same manual transfer population')
    return dict(report, means_us={name: report[name] / report['count'] for name in NAMES[2:]})
