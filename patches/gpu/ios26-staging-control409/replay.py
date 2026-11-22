#!/usr/bin/env python3
"""Build the staging-off control with identical v408 runtime inputs."""

import argparse
import hashlib
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
BASE = REPO / 'docs/evidence/k80-gpu-v408-staging-cdc-offline-2026-11-20.json'
ORIGINAL_SHA256 = '248bf4d653d57c9b98bf78336b853a0421bb4eaf6eea697127784058afc76634'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('project', type=Path)
    args = parser.parse_args()
    original = HERE.with_name('ios26-flat-prefix389') / 'replay.py'
    data = original.read_bytes()
    if hashlib.sha256(data).hexdigest() != ORIGINAL_SHA256:
        raise ValueError('The retained native recipe differs')
    edits = {
        'HERE = Path(__file__).resolve().parent': f'HERE = Path({str(original.parent)!r})',
        'EXPECTED_OBJECTS = {DISPLAY,': "EXPECTED_OBJECTS = {DISPLAY, 'ZornUiSceneService269',",
        "pinned('verify_result')": "pinned('verified_offline')",
        "baseline_version=baseline['version']": "baseline_version=408",
        'aliases.get(str(dep)) for dep in resolved if dep.name == name':
            'aliases.get(str(dep), str(dep)) for dep in resolved if dep.name == name',
        '''    retained_scene = live_recipe.with_name(live_recipe.name.removesuffix('.command.json'))
    assert retained_scene in ledger and retained_scene not in objects_by_input''':
            '''    parent_scene = live_recipe.with_name(live_recipe.name.removesuffix('.command.json'))
    scene = objects_by_input[parent_scene]
    live_recipe = scene.with_name(scene.name + '.command.json')''',
    }
    command = data.decode()
    for old, new in edits.items():
        count = 2 if old == "pinned('verify_result')" else 1
        if command.count(old) != count:
            raise ValueError('The native recipe edit points differ')
        command = command.replace(old, new)
    with TemporaryDirectory(prefix='zorn-staging-control-') as scratch:
        script = Path(scratch) / 'replay.py'
        script.write_text(command)
        subprocess.run([sys.executable, '-B', str(script), str(args.project.resolve()), '--label',
                        'v409-staging-control', '--baseline', str(BASE), '--patch', str(HERE / 'kernel.patch')],
                       check=True)


if __name__ == '__main__':
    main()
