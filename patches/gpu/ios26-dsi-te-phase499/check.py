#!/usr/bin/env python3
"""Exercise the linked manual transfer and replay a verified serial control."""
from pathlib import Path
import re
import runpy
import subprocess
import sys

source, output, control_wire, tag = sys.argv[1:]
source, output, control_wire = map(Path, (source, output, control_wire))
fixture = Path(__file__).with_name('check.cpp')
previous = fixture.parent.with_name('ios26-manual-live445') / 'check.cpp'
native = (source / 'ZornUiSceneService269.cpp').read_text()
output.mkdir(parents=True, exist_ok=True)
(output / 'busy-aggregate.inc').write_text(native[native.index('struct DsiBusyTiming498'):
                                              native.index('uint32_t dsiBusyPublished498')])
(output / 'manual-port.inc').write_text(previous.read_text().split('struct Pending {', 1)[0])
binary = output / 'dsi-te-phase'
subprocess.run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                '-I', str(source.resolve()), '-I', str(output.resolve()), str(fixture), '-o', str(binary)], check=True)
subprocess.run([str(binary.resolve())], check=True)

phase = runpy.run_path(str(fixture.with_name('inspect-phase.py')))
busy = runpy.run_path(str(fixture.parent.with_name('ios26-dsi-busy-timing498') / 'inspect-busy.py'))
raw = control_wire.read_bytes()
assert phase['inspect'](raw, tag) == (None, raw)
busy_record, _ = busy['inspect'](raw, tag)
control = next(row for row in raw.splitlines(keepends=True) if b',db498=' in row)
control = re.sub(rb',jb=[^,\r\n]+', b'', control)
population = busy_record['busy_observed_count']
field = f',te499=0/{population:x}/0/0/0'.encode()
augmented = control[:-2] + field + b'\r\n'
record, cleaned = phase['inspect'](augmented, tag)
assert cleaned == control and phase['bind'](record, busy_record)['busy_observed_count'] == population
for invalid in (augmented.replace(field, field * 2), augmented.replace(b',db498=', b',notbusy=')):
    try:
        phase['inspect'](invalid, tag)
    except ValueError:
        pass
    else:
        raise AssertionError('Accepted an invalid TE serial record')
try:
    phase['bind'](dict(record, unchanged=1), busy_record)
except ValueError:
    pass
else:
    raise AssertionError('Accepted a mismatched TE sample population')
print('PASS v499 original wire, paired telemetry, duplicate and population rejection')
