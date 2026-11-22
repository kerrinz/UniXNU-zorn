#!/usr/bin/env python3
"""Bind RGB-change counts to the same completed DSI scanout session."""
import re

PREFIX = b'K80 GPU PROGRESS '
FIELD = re.compile(rb',rgb453=([0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){4})$')
DSI = re.compile(rb',ls400=([0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){9})(?=,|$)')


def inspect(raw, tag, decode_sustained):
    if len(raw) > 529408 or not re.fullmatch(r'[0-9a-f]{32}', tag):
        raise ValueError('CDC bound or boot identity differs')
    prefix = PREFIX + tag.encode('ascii') + b' seq='
    lines = raw.split(b'\r\n')
    copies = 0
    expected = None
    report = None
    for index, row in enumerate(lines[:-1]):
        if not row.startswith(PREFIX):
            break
        if index >= 30 or len(row) > 3070 or not row.startswith(prefix + str(index).encode() + b','):
            raise ValueError('Unexpected progress envelope')
        if b',rgb453=' not in row:
            continue
        match = FIELD.search(row)
        dsi = DSI.findall(row)
        if not match or row.count(b',rgb453=') != 1 or len(dsi) != 1:
            raise ValueError('Expected RGB and DSI fields together once')
        pair = match[1], dsi[0]
        if expected is not None and pair != expected:
            raise ValueError('Published session copies differ')
        if expected is None:
            start, count, changed, first, last = (int(word, 16) for word in match[1].split(b'/'))
            summary = decode_sustained(dsi[0])
            if start != summary['start_us'] or count != summary['completed'] or changed > count:
                raise ValueError('RGB sample population differs from completed DSI')
            if changed:
                if (not summary['first_DSI_completion_us'] <= first <= last <= summary['last_DSI_completion_us']
                        or ((first == last) != (changed == 1))):
                    raise ValueError('Changed frame timestamps differ')
            elif first or last:
                raise ValueError('No changed frame can have a timestamp')
            restored = summary['result'] == 'restored'
            duration = summary['stop_us'] - start
            report = dict(start_us=start, stop_us=summary['stop_us'], sampled_transfers=count,
                          changed_rgb_grid=changed, first_changed_us=first or None,
                          last_changed_us=last or None, restored=restored,
                          sampled_changes_per_active_second=changed * 1_000_000 / duration if restored and duration else None,
                          physical_screen_fps=None)
            expected = pair
        copies += 1
        lines[index] = row[:match.start()]
    return dict(session=report, copies=copies), b'\r\n'.join(lines)
