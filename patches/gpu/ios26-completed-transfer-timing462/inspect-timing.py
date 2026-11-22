#!/usr/bin/env python3
"""Read phase totals for the complete sustained DSI population."""
import re

PREFIX = b'K80 GPU PROGRESS '
FIELD = re.compile(rb',tm462=([0-9a-f]{1,8}/[0-9a-f]{1,8}(?:/[0-9a-f]{1,16}){6})$')
SESSION = re.compile(rb',ls400=([0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){9})(?=,|$)')
PHASES = ('queue_to_draw', 'ready_to_program', 'program_to_completion')


def inspect(raw, tag, decode_sustained):
    if len(raw) > 529408 or not re.fullmatch(r'[0-9a-f]{32}', tag):
        raise ValueError('CDC bound or boot identity differs')
    prefix = PREFIX + tag.encode('ascii') + b' seq='
    lines = raw.split(b'\r\n')
    copies, expected, report = 0, None, None
    for index, row in enumerate(lines[:-1]):
        if not row.startswith(PREFIX):
            break
        if index >= 30 or len(row) > 3070 or not row.startswith(prefix + str(index).encode() + b','):
            raise ValueError('Unexpected progress envelope')
        if b',tm462=' not in row:
            continue
        match = FIELD.search(row)
        dsi = SESSION.findall(row)
        if not match or row.count(b',tm462=') != 1 or len(dsi) != 1:
            raise ValueError('Expected timing and sustained DSI fields together once')
        pair = match[1], dsi[0]
        if expected is None:
            start, count, *times = (int(word, 16) for word in match[1].split(b'/'))
            summary = decode_sustained(dsi[0])
            if start != summary['start_us'] or not count or count != summary['completed']:
                raise ValueError('Timing population differs from the sustained DSI session')
            totals, maxima = times[:3], times[3:]
            if any(not maximum <= total <= maximum * count for total, maximum in zip(totals, maxima)):
                raise ValueError('Timing total and maximum disagree')
            duration = summary['stop_us'] - start
            if totals[2] < count or totals[1] + totals[2] > duration:
                raise ValueError('Synchronous display waits exceed the valid session time')
            phases = {name: dict(total_us=total, mean_us=total / count, max_us=maximum)
                      for name, total, maximum in zip(PHASES, totals, maxima)}
            report = dict(start_us=start, stop_us=summary['stop_us'], completed=count,
                          phases=phases, restored=summary['result'] == 'restored')
            expected = pair
        elif pair != expected:
            raise ValueError('Published timing copies differ')
        copies += 1
        lines[index] = row[:match.start()]
    return dict(session=report, copies=copies), b'\r\n'.join(lines)
