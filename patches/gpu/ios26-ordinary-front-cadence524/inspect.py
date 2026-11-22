"""Bind ordinary copy counters to their concurrent K80 interface observations."""
from pathlib import Path
import re
import runpy

pair = runpy.run_path(Path(__file__).resolve().parents[1] / 'ios26-native-cadence-pair508/inspect.py')
field = re.compile(rb',cp524=([a-f0-9]{1,8}(?:/[a-f0-9]{1,8}){3})(?=,|\r\n)')
bind = pair['bind']


def inspect(raw, tag):
    result, clean = pair['inspect'](raw, tag)
    matches = []
    prefix = b'K80 GPU PROGRESS ' + tag.encode() + b' seq='
    for index, row in enumerate(raw.split(b'\r\n')):
        if not row.startswith(prefix):
            break
        if b',cp524=' not in row and b',ar508=' not in row:
            continue
        fields = field.findall(row + b'\r\n')
        if len(fields) != 1 or row.count(b',cp524=') != 1 or b',ar508=' not in row:
            raise ValueError('Unpaired ordinary cadence record')
        matches.append(tuple(int(part, 16) for part in fields[0].split(b'/')))
    if result is None and not matches:
        return None, clean
    if not result or len(matches) != result['copies'] or len(set(matches)) != 1:
        raise ValueError('Ordinary cadence copies disagree')
    before, after, faster_before, faster_after = matches[0]
    for name, first, last in [('inherited', before, after), ('two_te', faster_before, faster_after)]:
        if first and last and last < first:
            raise ValueError('Ordinary copy counter regressed')
        result[name].update(copied_before=first, copied_after=last,
                            copied_delta=last-first if first and last else None)
    if after and faster_before and after > faster_before:
        raise ValueError('Copy counter regressed across cadence change')
    # Remove only the same tagged rows that supplied verified observations.
    rows = clean.splitlines(keepends=True)
    for i, row in enumerate(rows):
        if not row.startswith(prefix):
            break
        rows[i] = field.sub(b'', row)
    return result, b''.join(rows)
