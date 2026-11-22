"""Split a matched swap's post-fence delay using the same job's release timestamps."""
import base64
from pathlib import Path
import re
import runpy
import struct

base = runpy.run_path(str(Path(__file__).resolve().parents[1] /
                          'ios26-retirement-delay563/inspect.py'))['inspect']

def inspect(rows, tag):
    previous = base(rows, tag)
    samples = set()
    for row in rows:
        if b',jr565=' not in row:
            continue
        field = re.search(rb',jr565=([A-Za-z0-9+/]{16})(?=,|$)', row)
        if not field or row.count(b',jr565=') != 1 or b',rr563=' not in row or b',fm561=' not in row:
            raise ValueError('Malformed or unpaired release entry')
        samples.add(struct.unpack('<3I',base64.b64decode(field[1],validate=True)))
    if len(samples) != 1:
        raise ValueError('Missing or conflicting release timestamps')
    entered, before, after = samples.pop()
    frame = previous['frame']
    if not entered:
        if before or after: raise ValueError('Cache stamps without release entry')
        return dict(retirement=previous, observed_entry=False)
    if not frame['matched'] or bool(before)!=bool(after):
        raise ValueError('Unpaired job or cache timestamps')
    end = previous.get('retirement_us',frame['readable_us'])
    if entered>end or (before and not entered<=before<=after<=end):
        raise ValueError('Release phases out of order')
    start = max(frame['cp_observation_us'],frame['queue_us'])
    cuts=[start,max(start,entered)]
    splits={'before_exact_release':cuts[1]-cuts[0]}
    if before:
        splits.update(release_to_cache=max(start,before)-cuts[-1],
                      acquire_imported=max(start,after)-max(start,before))
        cuts.extend([max(start,before),max(start,after)])
    splits['after_last_stamp_to_retirement' if previous['observed_retirement'] else 'after_last_stamp_to_readable']=max(start,end)-cuts[-1]
    return dict(retirement=previous,observed_entry=True,release_entry_us=entered,
                cache_begin_us=before,cache_end_us=after,post_observation_and_queue_us=splits)
