"""Decode dedicated sample packets from the exact serial archive and check coverage."""
import json
import re
import sys
from pathlib import Path

trial = Path(sys.argv[1])
tag = json.loads((trial.parent / "boot-review.json").read_text())["boot_tag"]
wire = (trial / "cdc.raw").read_bytes()
assert b"K80 GPU PROGRESS " + tag.encode() + b" " in wire
header = re.compile(rb"K80 CAD571 (\d+) (\d+) ([a-f0-9]{16})\r\n")
sample = re.compile(rb"K80 CADS571 (\d+) ([a-f0-9]+) (\d+) (\d+) (\d+) (\d+) (\d+)\r\n")
packets = list(header.finditer(wire))
rows = []
peaks = [None, None]
for i, packet in enumerate(packets):
    slot, emitted, thermal = packet.groups()
    assert int(packets[0][1]) >= 16 and int(slot) == int(packets[0][1]) + i and int(slot) < 38
    thermal = int(thermal, 16)
    for k, (shift, count) in enumerate(((0, (thermal >> 22) & 31), (11, (thermal >> 27) & 31))):
        if count:
            temp = ((thermal >> shift) & 2047) - 400
            peaks[k] = temp if peaks[k] is None else max(peaks[k], temp)
    pos = packet.end()
    first = len(rows)
    while m := sample.match(wire, pos):
        seq, cfg, begin, end, scans, mdp, copies = m.groups()
        seq, cfg, begin, end, scans, mdp, copies = int(seq), int(cfg,16), *map(int,(begin,end,scans,mdp,copies))
        assert seq == len(rows) and (not rows or begin >= rows[-1][3])
        assert cfg in (0x80000002, 0x8000003c) and 990000 <= end-begin <= 1500000
        assert end <= int(emitted)
        rows.append((seq,cfg,begin,end,scans,mdp,copies))
        pos = m.end()
    assert len(rows) > first
    if i+1 < len(packets):
        assert pos == packets[i+1].start()
assert len(rows) == wire.count(b"K80 CADS571 ")
assert rows and len(packets) <= 22
fast = [row for row in rows if row[1] == 0x80000002]
assert rows[:len(fast)] == fast
gaps = [b[2]-a[3] for a,b in zip(fast,fast[1:])]
print(json.dumps(dict(tag=tag,packets=len(packets),samples=len(rows),active_samples=len(fast),
    first_us=fast[0][2],last_active_us=fast[-1][3],max_gap_us=max(gaps,default=0),
    last_sample=rows[-1],restore_sample=rows[-1][1]==0x8000003c,
    scan_range=[min(r[4] for r in fast),max(r[4] for r in fast)],
    copy_range=[min(r[6] for r in fast),max(r[6] for r in fast)],peak_deci_c=peaks),indent=2))
