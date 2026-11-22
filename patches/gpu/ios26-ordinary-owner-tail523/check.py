#!/usr/bin/env python3
"""Exercise long ownership and optical cutoffs with the linked source and wire."""
import base64
from pathlib import Path
import runpy
import subprocess
import sys

source, out = (Path(arg).resolve() for arg in sys.argv[1:])
out.mkdir(parents=True, exist_ok=False)
fixture = out / 'owner-tail.cpp'
fixture.write_text('''
#include <cassert>
#include <cstdio>
#include "ZornSustainedScanout400.h"
#include "ZornScanoutSeconds482.h"
namespace S = ZornSustainedScanout400;
int main() {
    static_assert(S::tailTicks(96, 90, 24) == 0);
    static_assert(S::tailTicks(96, 96, 24) == 0);
    static_assert(S::tailTicks(96, 100, 24) == 4);
    static_assert(S::tailTicks(96, 140, 24) == 24);
    static_assert(S::tailTicks(UINT64_MAX - 3, UINT64_MAX, 24) == 3);
    S::Summary summary;
    ZornScanoutSeconds482::Trace cadence;
    const uint64_t start = 137000000;
    const uint64_t end = start + S::DurationUs;
    for (unsigned i = 0; i < 2879; ++i) {
        const uint64_t now = start + (i+1)*33333;
        assert(summary.canAttempt(now, end));
        bool byTime = now >= start + S::OpticalWindowUs;
        assert(S::unmarked(summary.completed, now, start + S::OpticalWindowUs)
               == (byTime || i >= S::OpticalLastFrame));
        ++summary.attempts;
        summary.noteCompletion(uint32_t(now));
        cadence.note(uint32_t(start), now, true);
    }
    assert(!cadence.invalid && !summary.canAttempt(end, end));
    assert(!S::unmarked(2046, start, start + S::OpticalWindowUs));
    assert(S::unmarked(2047, start, start + S::OpticalWindowUs));
    assert(summary.canAttempt(end-1, end));
    summary.attempts = S::MaxAttempts;
    assert(!summary.canAttempt(end-1, end));
    std::puts("PASS independent 11-bit marker, 96-second deadline, and 3072 attempt bound");
}
''')
binary = out / 'owner-tail'
subprocess.run(['/usr/bin/clang++', '-std=c++17', '-fsanitize=address,undefined',
                '-I', str(source), str(fixture), '-o', str(binary)], check=True)
subprocess.run([str(binary)], check=True)

api = runpy.run_path(Path(__file__).with_name('inspect.py'))
inspect = api['inspect']
tag = 'a' * 32
prefix = b'K80 GPU PROGRESS ' + tag.encode() + b' seq='
start = 136_000_000
stop = start + api['DURATION'] + 3_000_000
records = dict(ls521=(start, stop, start+1, stop-1, 2905, 2879, 26, 12, 11, 0),
               tl521=(6, 6, 1880, 2904, 2878, 26, start+40_000, stop-1),
               ov521=(start+60_000_000, start+60_020_000, 1800),
               au521=(api['DURATION'], 0x8000003c, stop+1_000_000, stop+2_001_000, 2, 3, 0),
               rgb453=(start, 2879, 2879, start+1, stop-1))
row = b''.join(f',{k}='.encode()+b'/'.join(f'{word:x}'.encode() for word in value)
               for k, value in records.items())
row += b',pc523=' + base64.b64encode(bytes([30, 30]*95+[0,0,10,10,10,10,9,9]+[0,0]*22))
wire = prefix+b'0,x=0\r\n'+prefix+b'1,x=0'+row+b'\r\n'
result, clean = inspect(wire, tag)
assert result['dynamic']['completed'] == 2878 and result['overlay']['clean_completions'] == 1079
assert result['sustained']['tail_completed'] == result['sustained']['tail_changed'] == 29
assert b'523=' not in clean and b'521=' not in clean and b',rgb453=' not in clean
for invalid in (row+row, row.replace(b',tl521=6/6/', b',tl521=6/0/'),
                row.replace(b',pc523=', b',pc523=a')):
    try:
        inspect(prefix+b'0,x=0'+invalid+b'\r\n', tag)
    except ValueError:
        continue
    raise AssertionError('Invalid long owner wire was accepted')
print('PASS full-length receipt and rejected duplicate, unsafe exit and invalid cadence')
