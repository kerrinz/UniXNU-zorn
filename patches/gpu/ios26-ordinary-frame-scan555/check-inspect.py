"""Exercise selection, missing evidence, scan wrap and mixed boot rejection."""
import base64
from pathlib import Path
import runpy
import struct


inspect = runpy.run_path(str(Path(__file__).with_name('inspect.py')))['inspect']
tag = 'ab' * 16
start = 20_000_100
frame = (1, 7, 109, start-900, start+100, start+800, 0xffffffff, 2, start+2000, 45)
scan = b',ns535=' + b'/'.join(f'{n:x}'.encode() for n in (start,start+5000000,2,1,2,1,0,0,8,2))


def encode(words):
    return b',fs555=' + base64.b64encode(struct.pack('<10I', *words))


rows = [f'K80 GPU PROGRESS {tag} seq={i},ok'.encode() for i in range(30)]
rows[-1] += scan + encode(frame)
result = inspect(rows, tag)['selected']
assert result['scan_boundaries'] == 3 and result['lease_and_writer_to_copy_us'] == 700
assert result['queue_to_lease_and_writer_us'] == 1000 and result['copy_to_later_scan_observation_us'] == 1200
empty = rows[-1].replace(encode(frame), encode([0]*10))
assert inspect(rows[:-1]+[empty], tag)['selected'] is None
for bad in (rows[-1][:-1], rows[-1]+encode(frame), rows[-1].replace(tag.encode(), b'a'*32),
            rows[-1].replace(encode(frame), b''), rows[-1].replace(scan, b''),
            rows[-1].replace(encode(frame), encode((2, *frame[1:]))),
            rows[-1].replace(encode(frame), encode((*frame[:7], 0, *frame[8:])))):
    try:
        inspect(rows[:-1]+[bad], tag)
    except ValueError:
        continue
    raise AssertionError('Invalid frame accepted')
