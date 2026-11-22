"""Exercise the two alternating frame records on a pinned v560 CDC capture."""
import base64
import hashlib
import json
from pathlib import Path
import re
import runpy
import struct
import sys

record = json.loads(Path(sys.argv[1]).read_bytes())
raw = Path(record['raw']['path']).read_bytes()
assert hashlib.sha256(raw).hexdigest() == record['raw']['sha256']
tag = record['boot_tag']
rows = re.findall(rb'K80 GPU PROGRESS ' + tag.encode() + rb' seq=[^\r\n]+(?=\r\n)', raw)
frame = record['frame_scan']
queued, readable, copied = (frame[k] for k in ('queued_us','readable_us','copied_us'))
seen = readable - 701
sample = (1, frame['swap'], frame['admission_fence'], queued, seen, readable, copied, 2)
def field(words):
    return b',fm561=' + base64.b64encode(struct.pack('<8I', *words))
def replay(words):
    return [re.sub(rb',fs555=[^,]+', field(words), row) if i % 2 else row for i,row in enumerate(rows)]
decode = runpy.run_path(str(Path(__file__).with_name('inspect.py')))['inspect']
paired = replay(sample)
assert all(len(after)<=len(before)<=3070 for before,after in zip(rows,paired))
assert all(any(key in row for row in paired) for key in (b',fm561=', b',fs555=', b',mp559=', b',pf554='))
assert decode(paired,tag)['queued_and_observed_to_readable_us'] == 701
assert decode(replay([0]*8),tag)['matched']==0
for bad in (rows, replay((1,*sample[1:4],readable+1,*sample[5:])),
            [re.sub(rb',fs555=[^,]+', field([0]*8), row) if i==28 else row for i,row in enumerate(paired)]):
    try:
        decode(bad,tag)
    except ValueError:
        continue
    raise AssertionError('accepted inconsistent wire capture')
print(f'{len(rows)} original packets, {sum(b",fm561=" in r for r in paired)} matched-field slots, maximum {max(map(len,paired))} bytes without CRLF')
