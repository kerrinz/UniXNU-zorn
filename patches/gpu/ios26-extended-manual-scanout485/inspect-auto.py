#!/usr/bin/env python3
"""Read the one-second autorefresh counters from a v485 serial capture."""

import re


FIELD = re.compile(rb',au479=([0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){6})(?=,|$)')
DURATION_US = 48_000_000


def inspect(raw, tag):
    prefix = b'K80 GPU PROGRESS ' + tag.encode('ascii') + b' '
    rows = raw.split(b'\r\n')
    record = None
    copies = 0
    for index, row in enumerate(rows[:-1]):
        if not row.startswith(prefix):
            break
        if b',au479=' not in row:
            continue
        match = FIELD.search(row)
        if not match or row.count(b',au479=') != 1 or len(row) + 2 > 3072:
            raise ValueError('Invalid autorefresh sample encoding')
        fields = tuple(int(field, 16) for field in match[1].split(b'/'))
        if record is not None and fields != record:
            raise ValueError('Autorefresh sample changed after publication')
        record = fields
        copies += 1
        rows[index] = row[:match.start()] + row[match.end():]
    if record is None:
        return None, raw
    window, config, start, stop, intf, mdp, te = record
    if (window != DURATION_US or config != 0x8000003c or not 0 < start < stop < 300_000_000
            or not 990_000 <= stop - start <= 1_500_000):
        raise ValueError('Autorefresh sample mode or time window differs')
    return dict(copies=copies, config=config, start_us=start, stop_us=stop,
                interface_delta=intf, mdp_delta=mdp, tear_read_delta=te), b'\r\n'.join(rows)


def check_window(sustained, post):
    if sustained is None:
        if post is not None:
            raise ValueError('Missing live DSI interval before autorefresh observation')
        return
    length = sustained['stop_us'] - sustained['start_us']
    if not 0 < length <= DURATION_US + 200_000:
        raise ValueError('Live DSI exceeded its bounded restore window')
    if sustained['result'] == 'restored' and not sustained['attempt_limit_reached'] and length < DURATION_US - 2:
        raise ValueError('Live DSI restored before its declared endpoint')
    if post is not None and (sustained['result'] != 'restored' or post['start_us'] < sustained['stop_us']):
        raise ValueError('Autorefresh counters overlap live DSI or follow an unverified restore')
    sustained['nominal_duration_us'] = DURATION_US
