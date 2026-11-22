"""Decode one-second DSI and RGB content bins from a K80 CDC capture."""

import base64
import re

PREFIX = b',pc485='
FIELD = re.compile(rb',pc485=([A-Za-z0-9+/]{131}=)(?=,|$)')
SECONDS = 49
SECOND_US = 1_000_000


def inspect(raw, tag):
    if len(raw) > 529408 or not re.fullmatch(r'[0-9a-f]{32}', tag):
        raise ValueError('CDC bound or boot identity differs')
    progress = b'K80 GPU PROGRESS ' + tag.encode('ascii') + b' seq='
    rows = raw.split(b'\r\n')
    first = None
    copies = 0
    for index, row in enumerate(rows[:-1]):
        if not row.startswith(b'K80 GPU PROGRESS '):
            break
        if index >= 30 or len(row) > 3070 or not row.startswith(progress + str(index).encode() + b','):
            raise ValueError('Unexpected progress envelope')
        if PREFIX not in row:
            continue
        field = FIELD.search(row)
        if not field or row.count(PREFIX) != 1 or b',ls400=' not in row or b',rgb453=' not in row:
            raise ValueError('Expected a single cadence field alongside its display summaries')
        if first is not None and first != field[1]:
            raise ValueError('Published cadence bins differ')
        first = field[1]
        copies += 1
        rows[index] = row[:field.start()] + row[field.end():]
    if first is None:
        return dict(copies=0, bins=None), raw
    packed = base64.b64decode(first, validate=True)
    if len(packed) != SECONDS * 2 or base64.b64encode(packed) != first:
        raise ValueError('Incorrect cadence wire length or padding')
    bins = list(zip(packed[::2], packed[1::2], strict=True))
    if any(changed > completed for completed, changed in bins):
        raise ValueError('More sampled changes than completed transfers')
    return dict(copies=copies, bins=bins), b'\r\n'.join(rows)


def bind(report, sustained, rgb):
    bins = report['bins']
    if bins is None:
        return report
    if sustained is None or rgb is None:
        raise ValueError('Missing display summaries')
    start_us, stop_us = sustained['start_us'], sustained['stop_us']
    completed = [i for i, row in enumerate(bins) if row[0]]
    changed = [i for i, row in enumerate(bins) if row[1]]
    if (sum(row[0] for row in bins) != sustained['completed']
            or sum(row[1] for row in bins) != rgb['changed_rgb_grid']
            or start_us != rgb['start_us']):
        raise ValueError('Cadence totals or session identity differ')
    def check_bound(indices, first, last):
        if indices and (indices[0], indices[-1]) != ((first - start_us) // SECOND_US,
                                                     (last - start_us) // SECOND_US):
            raise ValueError('Cadence bins disagree with first or last event')
    check_bound(completed, sustained['first_DSI_completion_us'], sustained['last_DSI_completion_us'])
    check_bound(changed, rgb['first_changed_us'], rgb['last_changed_us'])
    return dict(copies=report['copies'], start_us=start_us, stop_us=stop_us,
                bins=[dict(second=i, duration_us=min(SECOND_US, max(0, stop_us-start_us-i*SECOND_US)),
                           completed_DSI=count, sampled_RGB_changes=changed_count)
                      for i, (count, changed_count) in enumerate(bins)
                      if stop_us > start_us+i*SECOND_US or count],
                physical_screen_fps=None)
