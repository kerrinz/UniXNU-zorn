#!/usr/bin/env python3
"""Verify control input parity and exercise the paired CDC reader."""

import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys


REPO = Path(__file__).resolve().parents[3]
PROFILE = 'release/ios-26.6.2-23G90/zorn_ios26'
WIRE = 'host-tests/staging-cdc/synthetic.raw'


def load(path):
    return json.loads(path.read_text())


def verify_parity(enabled, disabled):
    parent, control = [load(root/'inputs.json') for root in (enabled, disabled)]
    old, new = parent['boot_tag'], control['boot_tag']
    assert control['previous_boot_tag'] == old != new
    display = 'MiniIOMobileFramebuffer.cpp'
    assert display in control['changed_sources']
    for name, pins in control['changed_sources'].items():
        a, b = [(root/'source'/name).read_bytes() for root in (enabled, disabled)]
        assert [hashlib.sha256(blob).hexdigest() for blob in (a, b)] == [pins['before'], pins['after']], name
        if name == display:
            setting = b'gScaledStage408, "fb_stage_scaled", '
            assert a.count(setting + b'1') == 1 and a.replace(setting + b'1', setting + b'0') == b
        elif name.startswith('record-identity/'):
            old_wire, new_wire = [','.join('0x'+tag[i:i+2] for i in range(0, len(tag), 2)).encode()
                                  for tag in (old, new)]
            assert a.count(old_wire) == 1 and a.replace(old_wire, new_wire) == b, name
        else:
            assert a.replace(old.encode(), new.encode()).replace(old[:12].upper().encode(),
                                                                 new[:12].upper().encode()) == b, name

    shared, packages = [], []
    for root, inputs in ((enabled, parent), (disabled, control)):
        release = root/PROFILE
        native = load(release/'kernel/native-inputs.json')
        objects = native['link_objects']
        rebuilt = set(inputs['recompiled'])
        assert len(objects) == 1400 and len(rebuilt) == 8 and rebuilt <= objects.keys()
        assert native['cpu_page_bytes'] == 16384 and native['undefined_symbols'] == 0
        shared.append(Counter(objects[path] for path in objects.keys() - rebuilt))
        packages.append(load(release/'package.manifest.json'))
    assert shared[0] == shared[1]
    for field in ('device', 'configuration', 'os_profile', 'kernel_command_line', 'kernel_command_line_bytes', 'revisions'):
        assert packages[0][field] == packages[1][field], field
    assert not re.search(r'(?:^|\s)fb_stage_scaled=', packages[0]['kernel_command_line'])
    return old, new, shared[0].total()


def check_pair(enabled, disabled, old, new):
    enabled_raw, disabled_raw = enabled/WIRE, disabled/WIRE
    synthetic = disabled_raw.read_bytes()
    tokens = re.findall(rb',st408=([^\r\n]+)', synthetic)
    assert len(tokens) > 1 and len(set(tokens)) == 1
    token = tokens[0]
    start = token.split(b'/', 1)[0]
    off = start + f'/0/0/0/0/0/0/0/0/{1400 * 1690:x}'.encode()
    off_file = disabled/'host-tests/staging-cdc/synthetic-disabled.raw'
    off_file.write_bytes(synthetic.replace(b',st408='+token, b',st408='+off))
    args = [sys.executable, '-B', str(REPO/'scripts/compare-ios26-stage.py')]
    tags = ['--enabled-tag', old, '--disabled-tag', new]
    report = json.loads(subprocess.check_output(args + [str(enabled_raw), str(off_file)] + tags))
    assert report['enabled']['stage_summary']['staged_DSI_completions'] == 980
    assert report['disabled']['stage_summary']['direct_DSI_completions'] == 1400
    assert report['whole_window_DSI_completion_rate_difference'] == 0
    assert report['physical_screen_fps'] is None and not report['OS_recovery_verified']
    for paths, ids, reason in (
        ((enabled_raw, disabled_raw), tags, 'Stage mode is missing or differs'),
        ((enabled_raw, off_file), tags[:-1] + [old], 'Expected two distinct boot IDs'),
        ((off_file, enabled_raw), tags, 'progress identity'),
    ):
        result = subprocess.run(args + list(map(str, paths)) + ids, capture_output=True, text=True)
        assert result.returncode and reason.lower() in result.stderr.lower(), result.stderr
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('enabled', type=Path)
    parser.add_argument('disabled', type=Path)
    opts = parser.parse_args()
    old, new, retained = verify_parity(opts.enabled, opts.disabled)
    report = check_pair(opts.enabled, opts.disabled, old, new)
    result = dict(passed=True, display_default_only=True, boot_arguments_equal=True,
                  other_source_changes_are_boot_identity_only=True, retained_objects_verified=retained,
                  negative_controls=3, synthetic_comparison=report)
    (opts.disabled/'host-tests/stage-control.json').write_text(json.dumps(result, indent=2)+'\n')
    print('PASS source and object parity, staged/direct CDC comparison, and three refused pairs')


if __name__ == '__main__':
    main()
