#!/usr/bin/env python3
"""Decode same-layout Auto Refresh observations from one K80 boot."""
import re

FIELD = re.compile(rb',ar526=([0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){7}),cp524=([0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){3})(?=,|\r\n)')


def inspect(raw, tag):
    if len(raw) > 119808 or not re.fullmatch('[0-9a-f]{32}', tag):
        raise ValueError('Invalid cadence comparison archive or boot identity')
    prefix = b'K80 GPU PROGRESS ' + tag.encode() + b' seq='
    rows, observation, copies = raw.splitlines(keepends=True), None, 0
    for index, row in enumerate(rows):
        if not row.startswith(prefix):
            break
        if b',ar526=' not in row and b',cp524=' not in row:
            continue
        match = FIELD.search(row)
        if (not match or row.count(b',ar526=') != 1 or row.count(b',cp524=') != 1 or not row.endswith(b'\r\n')
                or len(row) > 3072):
            raise ValueError('Invalid cadence comparison progress row')
        current = [int(word, 16) for word in (match[1] + b'/' + match[2]).split(b'/')]
        if observation is not None and observation != current:
            raise ValueError('Published cadence comparison changed')
        observation = current
        rows[index] = row[:match.start()] + row[match.end():]
        copies += 1
    if observation is None:
        return None, raw
    if not 0 < observation[0] < observation[1] <= observation[4] < observation[5] < 300_000_000:
        raise ValueError('Invalid cadence comparison interval')
    answer = dict(copies=copies, physical_ui_fps_measured=False)
    for name, config, offset in [('inherited', 0x8000003c, 0), ('two_te', 0x80000002, 4)]:
        start, stop, interface, mdp = observation[offset:offset+4]
        if not 990000 <= stop - start <= (1500000 if offset == 0 else 120500000):
            raise ValueError('Invalid cadence sample length')
        answer[name] = dict(config=config, start_us=start, stop_us=stop, interface_delta=interface, mdp_delta=mdp)
    before, after, first, last = observation[8:]
    if after and first and after > first:
        raise ValueError('Ordinary copy counter regressed at handoff')
    for mode, lo, hi in [('inherited', before, after), ('two_te', first, last)]:
        if lo and hi and hi < lo:
            raise ValueError('Ordinary copy counter regressed')
        answer[mode].update(copied_before=lo, copied_after=hi, copied_delta=hi-lo if lo and hi else None)
    return answer, b''.join(rows)


def bind(pair, session, post):
    if pair is None:
        return None
    if (not session or not post or session['result'] != 'restored'
            or not session['stop_us'] <= pair['inherited']['start_us']
            or not pair['two_te']['stop_us'] < post['start_us']):
        raise ValueError('Cadence comparison does not lie inside the display restore interval')
    return pair
