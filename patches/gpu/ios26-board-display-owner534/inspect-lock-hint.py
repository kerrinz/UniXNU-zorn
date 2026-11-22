"""Count camera-resolved intermediate levels during complete lock-hint fades in v534."""
import contextlib
import hashlib
import io
import json
from pathlib import Path
import runpy
import statistics
import sys


def fades(samples, low, high, step):
    result = {'rise': [], 'fall': []}
    side = None
    middle = []
    for _, value, _ in samples:
        edge = 'dark' if value <= low else 'bright' if value >= high else None
        if edge is None:
            middle.append(value)
            continue
        if side is not None and edge != side:
            direction = 1 if edge == 'bright' else -1
            previous = low if direction == 1 else high
            steps = 0
            for level in middle:
                if direction * (level - previous) >= step:
                    steps += 1
                    previous = level
            result['rise' if direction == 1 else 'fall'].append(steps)
        # A return to the same extreme restarts the uncompleted transition.
        side = edge
        middle.clear()
    return result


def window(samples, begin, end):
    rows = [r for r in samples if begin <= r[0] < end]
    if len(rows) < 2 or rows[-1][0]-rows[0][0] < end-begin-.15:
        raise ValueError('Incomplete camera interval')
    control = [r[2] for r in rows]
    if min(control) < 230 or max(control)-min(control)>12:
        raise ValueError('Home indicator reference is absent or unstable')
    results = {}
    for step in (8,16,32):
        groups = fades(rows,55,235,step)
        if not all(groups.values()):
            raise ValueError('No complete bidirectional hint cycles')
        results[str(step)] = {k:dict(per_fade=v, median=statistics.median(v)) for k,v in groups.items()}
    return dict(pts=[begin,end],frames=len(rows),indicator_range=[min(control),max(control)],levels=results)


def inspect(evidence):
    record=json.loads(evidence.read_bytes())
    if record['version']!=534:
        raise ValueError('Expected the calibrated v534 lock-screen recording')
    decoder=record['optical_decoder']
    script=Path(decoder['path'])
    if hashlib.sha256(script.read_bytes()).hexdigest()!=decoder['sha256']:
        raise ValueError('Camera sampling recipe differs')
    with contextlib.redirect_stdout(io.StringIO()):
        capture=runpy.run_path(str(script))
    if (capture['camera']!=record['handoff_camera'] or capture['arrival']['boot_tag']!=record['boot_tag']
            or capture['arrival']['native_words'][2:4]!=[record['restored'][k] for k in ('start_us','stop_us')]):
        raise ValueError('Camera and serial receipts disagree')
    anchor=capture['offset']
    samples=capture['samples']
    intervals={'early':(5,25),'middle':(50,70),'before_receipt':(anchor-27,anchor-7),
               'after_receipt':(anchor+2,anchor+22)}
    return dict(boot_tag=record['boot_tag'],video_sha256=record['handoff_camera']['sha256'],
                restore_receipt_estimated_pts=anchor,windows={k:window(samples,*r) for k,r in intervals.items()},
                scope='Intermediate grayscale levels of a complete lock-hint fade in camera exposures. '
                      'Host receipt gives an approximate video anchor. No individual display-frame identity or FPS.')


if __name__=='__main__':
    print(json.dumps(inspect(Path(sys.argv[1])),indent=2))
