"""Replay the real v563 terminal rows with complete, batched and interrupted phase records."""
import base64
import hashlib
import json
from pathlib import Path
import re
import runpy
import struct
import sys

record=json.loads(Path(sys.argv[1]).read_bytes())
raw=Path(record['raw']['path']).read_bytes()
assert hashlib.sha256(raw).hexdigest()==record['raw']['sha256']
tag=record['boot_tag']
rows=re.findall(rb'K80 GPU PROGRESS '+tag.encode()+rb' seq=[^\r\n]+(?=\r\n)',raw)
observed=record['retirement']
frame=observed['frame']
start=max(frame['queue_us'],frame['cp_observation_us'])
end=observed['retirement_us']
assert end>start+10
inspect=runpy.run_path(str(Path(__file__).with_name('inspect.py')))['inspect']
def replay(words):
    field=b',jr565='+base64.b64encode(struct.pack('<3I',*words))
    return [r+field if b',rr563=' in r and len(r)+len(field)<=3070 else r for r in rows]
for entry,before,after in ((start+2,start+5,end-2),(start-2,0,0),(0,0,0)):
    result=inspect(replay((entry,before,after)),tag)
    if entry:
        parts=result['post_observation_and_queue_us']
        assert sum(parts.values())==end-start
        if before: assert parts['acquire_imported']==after-before
        else: assert 'acquire_imported' not in parts
    else: assert not result['observed_entry']
for bad in (rows,replay((end+1,0,0)),replay((start,start+2,0)),replay((0,start,end))):
    try: inspect(bad,tag)
    except ValueError: continue
    raise AssertionError('Accepted inconsistent release phase record')
print('Verified exact-fence release decomposition, grouped cache acquisition, and malformed rows')
