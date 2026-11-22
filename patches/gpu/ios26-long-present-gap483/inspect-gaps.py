"""Recover the longest completed-transfer intervals from a tagged CDC stream."""

import base64
import re
import struct

FIELD = re.compile(rb',lg483=([A-Za-z0-9+/]{75}=)(?=,|$)')
PREFIX = b',lg483='
MINIMUM_US = 1_000_000


def inspect(raw, tag):
    if len(raw) > 529408 or not re.fullmatch(r'[0-9a-f]{32}', tag):
        raise ValueError('CDC bound or boot identity differs')
    prefix = b'K80 GPU PROGRESS ' + tag.encode('ascii') + b' seq='
    lines = raw.split(b'\r\n')
    selected, copies = None, 0
    for index, row in enumerate(lines[:-1]):
        if not row.startswith(b'K80 GPU PROGRESS '):
            break
        if index >= 30 or len(row) > 3070 or not row.startswith(prefix + str(index).encode() + b','):
            raise ValueError('Unexpected progress envelope')
        if PREFIX not in row:
            continue
        field = FIELD.search(row)
        if not field or row.count(PREFIX) != 1 or b',pg470=' not in row or b',ls400=' not in row:
            raise ValueError('Expected one long-gap field alongside display summaries')
        if selected is not None and selected != field[1]:
            raise ValueError('Published long-gap copies differ')
        selected = field[1]
        copies += 1
        lines[index] = row[:field.start()] + row[field.end():]
    if selected is None:
        return dict(copies=0, intervals=None), raw
    binary = base64.b64decode(selected, validate=True)
    if len(binary) != 56 or base64.b64encode(binary) != selected:
        raise ValueError('Invalid long-gap wire length or padding')
    intervals = []
    previous_duration = None
    for start, draw, end, queue, gpu, writer, clear in struct.iter_unpack('<7I', binary):
        duration = end - start
        if not any((start, draw, end, queue, gpu, writer, clear)):
            previous_duration = 0
            continue
        if (not 0 < start <= draw < end < 300_000_000 or duration < MINIMUM_US or
                sum((queue, gpu, writer, clear)) > draw-start or
                (previous_duration is not None and duration > previous_duration)):
            raise ValueError('Invalid long-gap ordering, timestamp or attributed time')
        intervals.append(dict(previous_done_us=start, next_draw_us=draw, next_done_us=end,
            duration_us=duration, queue_sleep_us=queue, gpu_progress_sleep_us=gpu,
            writer_progress_sleep_us=writer, clear_kept_us=clear,
            other_before_draw_us=draw-start-sum((queue,gpu,writer,clear)), draw_to_done_us=end-draw))
        previous_duration = duration
    ordered = sorted(intervals, key=lambda row: row['previous_done_us'])
    if len(ordered) == 2 and ordered[0]['next_done_us'] > ordered[1]['previous_done_us']:
        raise ValueError('Long-gap intervals overlap')
    return dict(copies=copies, intervals=ordered), b'\r\n'.join(lines)


def bind(report, sustained, cadence):
    intervals = report['intervals']
    if intervals is None:
        return report
    if not sustained or not cadence['bins']:
        raise ValueError('Missing DSI session or cadence bins')
    start_us = sustained['start_us']
    for interval in intervals:
        lo, hi = interval['previous_done_us'], interval['next_done_us']
        if not sustained['first_DSI_completion_us'] <= lo < hi <= sustained['last_DSI_completion_us']:
            raise ValueError('Long gap outside confirmed completion bounds')
        interval['fully_covered_zero_seconds'] = []
        for row in cadence['bins']:
            bin_start = start_us + row['second'] * 1_000_000
            if lo < bin_start and bin_start + row['duration_us'] <= hi and row['duration_us'] == 1_000_000:
                if row['completed_DSI']:
                    raise ValueError('Unexpected completions inside long gap')
                interval['fully_covered_zero_seconds'].append(row['second'])
    return report
