#!/usr/bin/env python3
"""Rebuild the K80 live scanout wait on the exact v405 native ledger."""

import argparse
import hashlib
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
BASE = REPO/'docs/evidence/k80-gpu-v405-filtered-row-reuse-offline-2026-11-20.json'
ORIGINAL_SHA256 = '248bf4d653d57c9b98bf78336b853a0421bb4eaf6eea697127784058afc76634'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('project', type=Path)
    args = parser.parse_args()
    original = HERE.with_name('ios26-flat-prefix389')/'replay.py'
    data = original.read_bytes()
    if hashlib.sha256(data).hexdigest() != ORIGINAL_SHA256:
        raise ValueError('The retained native recipe differs')
    edits = {
        'HERE = Path(__file__).resolve().parent': f'HERE = Path({str(original.parent)!r})',
        'EXPECTED_OBJECTS = {DISPLAY,': '''SCENE = 'ZornUiSceneService269'
CHANGE = {f'{SCENE}.cpp','ZornDpuAutoRefreshTransfer340.h','ZornScanoutLive348.h'}
CHECK = Path('''+repr(str(HERE/'check.py'))+''')
EXPECTED_OBJECTS = {SCENE,''',
        r'''    if len(patch_stats) != 1 or patch_stats[0].split('\t')[-1] != f'{DISPLAY}.cpp':
        raise ValueError('Expected a patch limited to MiniIOMobileFramebuffer.cpp')''':
            r'''    if {line.split('\t')[-1] for line in patch_stats} != CHANGE:
        raise ValueError('Expected the one-TE completion route source and headers')''',
        '''    changed = {f'{DISPLAY}.cpp', 'ZornUsbCdc26.c', 'ZornUfsOwner26.cpp',
               *(f'record-identity/{name}' for name in identities)}
    for name in sorted(changed):
        exact(source / name, before['changed_sources'][name]['after'])''':
            '''    assert baseline['version'] == 405
    changed = {*CHANGE, 'ZornUsbCdc26.c', 'ZornUfsOwner26.cpp',
               *(f'record-identity/{name}' for name in identities)}
    for name in sorted(changed - CHANGE):
        exact(source / name, before['changed_sources'][name]['after'])''',
        '''    def relocate(text):
        return text.replace(str(source), str(staged))''':
            '''    scene, = [path for path in dependencies if path.stem.endswith('-' + SCENE)]
    parent_dependencies = set(scene.with_suffix('.d').read_text().split())
    assert {str(source/name) for name in CHANGE} <= parent_dependencies
    write(home/'prior-scanout-inputs.json', {name: sha(source/name) for name in sorted(CHANGE)})
    probe, = home.parent.glob('k80-gpu-v340-*/host-autorefresh/probe.cpp')
    subprocess.run([sys.executable, '-B', str(CHECK), '--source', str(staged), '--reference-fixture', str(probe),
                    '--out', str(home/'host-tests/completion-cadence')], check=True)

    def relocate(text):
        return text.replace(str(source), str(staged))''',
        'aliases.get(str(dep)) for dep in resolved if dep.name == name':
            'aliases.get(str(dep), str(dep)) for dep in resolved if dep.name == name',
        '''    display, = [p for p in objects_by_input.values() if p.stem.endswith('-' + DISPLAY)]''':
            '''    refresh = Path(before['refresh_compile_recipe'])
    display = refresh.with_name(refresh.name.removesuffix('.command.json'))
    assert display in ledger and display not in objects_by_input
    assert REFRESH_ARG in read(refresh)['arguments']''',
        '''    retained_scene = live_recipe.with_name(live_recipe.name.removesuffix('.command.json'))
    assert retained_scene in ledger and retained_scene not in objects_by_input''':
            '''    parent_scene = live_recipe.with_name(live_recipe.name.removesuffix('.command.json'))
    new_scene = objects_by_input[parent_scene]
    live_recipe = new_scene.with_name(new_scene.name + '.command.json')''',
    }
    command = data.decode()
    for old, new in edits.items():
        if command.count(old) != 1:
            raise ValueError('The native recipe edit points differ')
        command = command.replace(old, new)
    with TemporaryDirectory(prefix='zorn-dsi-completion-cadence-') as scratch:
        script = Path(scratch)/'replay.py'
        script.write_text(command)
        subprocess.run([sys.executable, '-B', str(script), str(args.project.resolve()), '--label',
                        'v406-dsi-completion-cadence', '--baseline', str(BASE), '--patch', str(HERE/'kernel.patch')], check=True)


if __name__ == '__main__':
    main()
