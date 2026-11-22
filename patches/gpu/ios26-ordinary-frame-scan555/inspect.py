"""Decode the selected ordinary GPU swap from a boot-tagged CDC progress capture."""
import argparse
import base64
import json
from pathlib import Path
import re
import runpy
import struct


scan_inspect = runpy.run_path(str(Path(__file__).resolve().parents[1] /
                                  'ios26-native-rgb-scan535/inspect.py'))['inspect']


def inspect(rows, tag):
    scan = scan_inspect(rows, tag)
    snapshot = None
    for row in rows:
        if b',fs555=' not in row:
            continue
        field = re.search(rb',fs555=([A-Za-z0-9+/]{54}==)(?=,|$)', row)
        if not field or row.count(b',fs555=') != 1 or b',ns535=' not in row:
            raise ValueError('Invalid or unpaired ordinary frame field')
        raw = base64.b64decode(field[1], validate=True)
        if base64.b64encode(raw) != field[1] or (snapshot is not None and snapshot != raw):
            raise ValueError('Noncanonical or conflicting frame snapshot')
        snapshot = raw
    if snapshot is None:
        raise ValueError('Missing ordinary frame field')
    count, swap, fence, queued, acquired, copied, first, last, observed, rgb = struct.unpack('<10I', snapshot)
    if not count:
        if any(snapshot):
            raise ValueError('Empty selection with nonzero sample')
        return dict(matching_changes=0, selected=None)
    boundaries = (last - first) & 0xffffffff
    # observed is timestamped after the second signature read. A read started
    # before stop_us may validly finish after the end of the window.
    if (count > scan['changed_qualified_grids'] or not fence or
            not queued <= acquired <= copied <= observed or
            not scan['start_us'] <= copied < scan['stop_us'] or not 2 <= boundaries <= 601):
        raise ValueError('Inconsistent ordinary frame sample')
    return dict(matching_changes=count, selected=dict(swap=swap, admission_fence=fence,
                sampled_rgb_signature=rgb, scan_boundaries=boundaries,
                queue_to_lease_and_writer_us=acquired-queued,
                lease_and_writer_to_copy_us=copied-acquired,
                copy_to_later_scan_observation_us=observed-copied),
                selection='Largest observed lease-and-writer to completed copy interval among qualifying changes',
                physical_fps=None)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('tag')
    parser.add_argument('capture', type=Path, help='Thirty ordered CDC progress lines from the same boot')
    args = parser.parse_args()
    print(json.dumps(inspect(args.capture.read_bytes().splitlines(), args.tag), indent=2))
