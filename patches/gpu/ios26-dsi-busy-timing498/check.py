#!/usr/bin/env python3
"""Run the manual-path fixture and check DSI busy serial binding."""
from pathlib import Path
import runpy
import subprocess
import sys

source, output, control_wire, tag = sys.argv[1:]
source, output, control_wire = map(Path, (source, output, control_wire))
fixture = Path(__file__).with_name('check.cpp')
previous = fixture.parent.with_name('ios26-manual-live445') / 'check.cpp'
native = (source / 'ZornUiSceneService269.cpp').read_text()
begin = native.index('struct DsiBusyTiming498')
end = native.index('uint32_t dsiBusyPublished498', begin)
output.mkdir(parents=True, exist_ok=True)
(output / 'busy-aggregate.inc').write_text(native[begin:end])
(output / 'manual-port.inc').write_text(previous.read_text().split('struct Pending {', 1)[0])
binary = output / 'dsi-busy'
subprocess.run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                '-I', str(source.resolve()), '-I', str(output.resolve()), str(fixture), '-o', str(binary)], check=True)
subprocess.run([str(binary.resolve())], check=True)

api = runpy.run_path(str(fixture.with_name('inspect-busy.py')))
link_api = runpy.run_path(str(fixture.parent.with_name('ios26-manual-link-timing493') / 'inspect-link.py'))
raw = control_wire.read_bytes()
baseline, _ = link_api['inspect'](raw, tag)
assert api['inspect'](raw, tag) == (None, raw)
# Remove the optional journal chunk from a test copy to fit the additional field.
import re
control, = [row for row in raw.splitlines(keepends=True) if b',dl493=' in row][:1]
control = re.sub(rb',jb=[^,\r\n]+', b'', control)
start, total = baseline['start_us'], baseline['count']
field = f',db498={start:x}/{total:x}/1/1/64/c8'.encode()
augmented = control[:-2] + field + b'\r\n'
parsed, cleaned = api['inspect'](augmented, tag)
assert cleaned == control
result = api['bind'](parsed, baseline)
assert result['unobserved_count'] == total - 2
assert list(result['means_us'].values()) == [100, 200]
for bad in (augmented.replace(b',dl493=', b',wrong='), augmented.replace(field, field * 2),
            augmented.replace(b'/1/1/64/c8', b'/0/1/64/c8')):
    try:
        api['inspect'](bad, tag)
    except ValueError:
        pass
    else:
        raise AssertionError('accepted an invalid DSI busy record')
try:
    api['bind'](parsed, dict(baseline, count=total - 1))
except ValueError:
    pass
else:
    raise AssertionError('accepted a different completed population')
print('PASS v498 serial cleanup, companion binding, and invalid sample rejection')
