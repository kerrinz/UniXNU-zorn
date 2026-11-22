"""Decode exact producer-fence observations paired with an ordinary scan-qualified copy."""
import base64
from pathlib import Path
import re
import runpy
import struct

inspect_scan = runpy.run_path(str(Path(__file__).resolve().parents[1] /
    'ios26-native-rgb-scan535/inspect.py'))['inspect']


def inspect(rows, tag):
    scan = inspect_scan(rows, tag)
    snapshots = set()
    for row in rows:
        if b',fm561=' not in row:
            continue
        match = re.search(rb',fm561=([A-Za-z0-9+/]{43}=)(?=,|$)', row)
        if not match or row.count(b',fm561=') != 1 or b',ns535=' not in row:
            raise ValueError('Unpaired or malformed fence observation')
        data = base64.b64decode(match[1], validate=True)
        if base64.b64encode(data) != match[1]:
            raise ValueError('Noncanonical fence observation')
        snapshots.add(data)
    if len(snapshots) != 1:
        raise ValueError('Missing or conflicting immutable fence observation')
    count, swap, fence, queued, seen, readable, copied, boundaries = struct.unpack('<8I', snapshots.pop())
    if not count:
        if any((swap, fence, queued, seen, readable, copied, boundaries)):
            raise ValueError('Empty fence sample has payload')
        return dict(matched=0, selected=None)
    if not (count <= scan['changed_qualified_grids'] and fence and seen and queued and
            max(queued, seen) <= readable <= copied and scan['start_us'] <= copied < scan['stop_us']
            and 2 <= boundaries <= 601):
        raise ValueError('Inconsistent fence timeline')
    return dict(matched=count, swap=swap, admission_fence=fence, queue_us=queued,
                cp_observation_us=seen, readable_us=readable, copy_us=copied,
                queued_and_observed_to_readable_us=readable-max(queued, seen),
                readable_to_copy_us=copied-readable, scan_boundaries=boundaries)
