#!/usr/bin/env python3
"""Bind presenter idle and wait totals to one sustained DSI session."""
import re

GAP = re.compile(rb',pg470=([0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){7})$')
SESSION = re.compile(rb',ls400=([0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){9})(?=,|$)')
PARTS = ('queue_sleep', 'gpu_progress_sleep', 'writer_progress_sleep', 'clear_kept')
PREFIX = b'K80 GPU PROGRESS '


def inspect(raw, tag, decode_sustained):
    if len(raw) > 529408 or not re.fullmatch(r'[0-9a-f]{32}', tag):
        raise ValueError('CDC bound or boot identity differs')
    header = PREFIX + tag.encode('ascii') + b' seq='
    lines = raw.split(b'\r\n')
    copies, expected, report = 0, None, None
    for index, row in enumerate(lines[:-1]):
        if not row.startswith(PREFIX):
            break
        if index >= 30 or len(row) > 3070 or not row.startswith(header + str(index).encode() + b','):
            raise ValueError('Unexpected progress envelope')
        if b',pg470=' not in row:
            continue
        match = GAP.search(row)
        dsi = SESSION.findall(row)
        if not match or row.count(b',pg470=') != 1 or len(dsi) != 1:
            raise ValueError('Expected one gap field with one sustained session')
        pair = match[1], dsi[0]
        if expected is None:
            start, count, total, maximum, *parts = (int(token, 16) for token in match[1].split(b'/'))
            session = decode_sustained(dsi[0])
            if start != session['start_us'] or not count or count != session['completed'] - 1:
                raise ValueError('Gap population differs from the completed transfer population')
            span = session['last_DSI_completion_us'] - session['first_DSI_completion_us']
            if not maximum <= total <= maximum * count or total >= span or sum(parts) > total:
                raise ValueError('Gap timings exceed intervals between confirmed transfers')
            report = dict(start_us=start, gaps=count, total_us=total, mean_us=total/count,
                          max_us=maximum, parts_us=dict(zip(PARTS, parts)),
                          other_us=total-sum(parts))
            expected = pair
        elif pair != expected:
            raise ValueError('Published gap copies differ')
        copies += 1
        lines[index] = row[:match.start()]
    return dict(session=report, copies=copies), b'\r\n'.join(lines)
