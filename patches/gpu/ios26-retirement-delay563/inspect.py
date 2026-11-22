"""Split the existing matched swap at its issuer retirement timestamp."""
from pathlib import Path
import re
import runpy

base = runpy.run_path(str(Path(__file__).resolve().parents[1] /
                          'ios26-fence-to-copy561/inspect.py'))['inspect']

def inspect(rows, tag):
    frame = base(rows, tag)
    times = set()
    for row in rows:
        if b',rr563=' not in row:
            continue
        field = re.search(rb',rr563=([0-9a-f]{1,8})(?=,|$)', row)
        if not field or row.count(b',rr563=') != 1 or b',fm561=' not in row:
            raise ValueError('Malformed or unpaired retirement field')
        times.add(int(field[1], 16))
    if len(times) != 1:
        raise ValueError('Conflicting or absent retirement record')
    retired = times.pop()
    if not retired:
        return dict(frame=frame, observed_retirement=False)
    if not frame['matched'] or retired > frame['readable_us']:
        raise ValueError('Retirement observation is inconsistent with acquired lease')
    start = max(frame['cp_observation_us'], frame['queue_us'])
    return dict(frame=frame, observed_retirement=True, retirement_us=retired,
                cp_observed_after_retirement=frame['cp_observation_us']>retired,
                queued_and_observed_to_retirement_us=max(0,retired-start),
                remaining_to_readable_us=frame['readable_us']-max(start,retired))
