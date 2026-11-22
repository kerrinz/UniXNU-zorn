"""Decode bounded ordinary native GOP sampling without equating it to screen FPS."""
import re

FIELDS = ('start_us','stop_us','copies','changed_grids','qualified','changed_qualified_grids',
          'endpoint_mismatches','read_failures','probe_us','pairs')

def inspect(rows, tag):
    if not re.fullmatch(r'[0-9a-f]{32}',tag) or len(rows)!=30:
        raise ValueError('Expected thirty tagged CDC progress packets')
    snapshots=[]
    for i,row in enumerate(rows):
        if len(row)>3070 or not row.startswith(f'K80 GPU PROGRESS {tag} seq={i},'.encode()):
            raise ValueError('Invalid progress row')
        if b',ns535=' not in row:
            continue
        words=re.findall(rb',ns535=([0-9a-f]{1,8}(?:/[0-9a-f]{1,8}){9})(?=,|$)',row)
        if len(words)!=1 or row.count(b',ns535=')!=1:
            raise ValueError('Invalid native scan payload')
        snapshots.append(tuple(int(w,16) for w in words[0].split(b'/')))
    if not snapshots or len(set(snapshots))!=1:
        raise ValueError('Missing or conflicting native scan snapshots')
    start,stop,copies,changed,good,vis,mismatch,failed,cost,pairs=snapshots[0]
    if not (0<start<stop<285000000 and stop-start==5000000 and changed<=max(copies-1,0)
            and good+mismatch<=pairs<=copies and vis<=max(good-1,0) and failed<=1):
        raise ValueError('Inconsistent native scan counters')
    return dict(zip(FIELDS,snapshots[0])) | dict(published_rows=len(snapshots),
        scope='64 sampled RGB values in ordinary GOP. Qualified copies had equal endpoint signatures and '
              'at least two interface scan boundaries before the next presenter write. Physical FPS unmeasured.')
