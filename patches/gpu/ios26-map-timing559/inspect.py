"""Read successful application BoMap phase totals alongside the presenter cost window."""
import base64
import re
import runpy
import struct
from pathlib import Path


cost_window = runpy.run_path(str(Path(__file__).resolve().parents[1] /
                                 'ios26-ordinary-present-cost549/inspect.py'))['inspect']


def inspect(rows, tag, armed_us, fast_stop_us):
    cost = cost_window(rows, tag, armed_us, fast_stop_us)
    if len(rows) != 30 or cost is None:
        raise ValueError('Missing ordinary presenter observation')
    payload = None
    for row in rows:
        if b',mp559=' not in row:
            continue
        match = re.search(rb',mp559=([A-Za-z0-9+/]{43}=)(?=,|$)', row)
        # The two frozen snapshots can fit in different packets. cost_window
        # validates the companion field and sequence for this same boot.
        if not match or row.count(b',mp559=') != 1:
            raise ValueError('Invalid map window field')
        data = base64.b64decode(match[1], validate=True)
        if base64.b64encode(data) != match[1] or (payload is not None and data != payload):
            raise ValueError('Conflicting or noncanonical map window')
        payload = data
    if payload is None:
        raise ValueError('Missing map window')
    begin, end, q0, d0, begin2, end2, q1, d1 = struct.unpack('<8I', payload)
    if not armed_us <= begin <= end < begin2 <= end2 <= fast_stop_us or q1 < q0 or d1 < d0:
        raise ValueError('Invalid endpoint times or regressing totals')
    return dict(presenter_window_ms=[cost['start_ms'], cost['stop_ms']],
                map_sample_brackets_us=[[begin, end], [begin2, end2]],
                successful_map_quiesce_us=q1-q0, successful_map_dispatch_with_gate_us=d1-d0,
                copied_frames=cost['copied_frames'])
