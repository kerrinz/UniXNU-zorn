#!/usr/bin/env python3
"""Build the v401 read-only schedule on the exact v400 native release."""

import argparse
import hashlib
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
ORIGINAL_SHA256 = '248bf4d653d57c9b98bf78336b853a0421bb4eaf6eea697127784058afc76634'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('project', type=Path)
    args = parser.parse_args()
    original = HERE.with_name('ios26-flat-prefix389')/'replay.py'
    data = original.read_bytes()
    if hashlib.sha256(data).hexdigest() != ORIGINAL_SHA256:
        raise ValueError('The retained display recipe differs')
    edits = {
        'HERE = Path(__file__).resolve().parent': f'HERE = Path({str(original.parent)!r})',
        'EXPECTED_OBJECTS = {DISPLAY,': '''SCENE = 'ZornUiSceneService269'
NEW_HEADER = 'ZornScreenProbeSync401.h'
EXPECTED_OBJECTS = {SCENE,''',
        r"""    if len(patch_stats) != 1 or patch_stats[0].split('\t')[-1] != f'{DISPLAY}.cpp':
        raise ValueError('Expected a patch limited to MiniIOMobileFramebuffer.cpp')""":
            r"""    if {line.split('\t')[-1] for line in patch_stats} != {f'{SCENE}.cpp', NEW_HEADER}:
        raise ValueError('Unexpected change outside the schedule implementation')""",
        """    changed = {f'{DISPLAY}.cpp', 'ZornUsbCdc26.c', 'ZornUfsOwner26.cpp',
               *(f'record-identity/{name}' for name in identities)}
    for name in sorted(changed):
        exact(source / name, before['changed_sources'][name]['after'])""":
            """    assert baseline['version'] == 400 and not (source / NEW_HEADER).exists()
    changed = {f'{SCENE}.cpp', NEW_HEADER, 'ZornUsbCdc26.c', 'ZornUfsOwner26.cpp',
               *(f'record-identity/{name}' for name in identities)}
    for name in sorted(changed - {NEW_HEADER}):
        exact(source / name, before['changed_sources'][name]['after'])""",
        """        for name in dependencies[path] & identities:""":
            """        if path.stem.endswith('-' + SCENE):
            assert staged / NEW_HEADER in resolved
            assert staged / 'record-identity/ZornPlatformRecordIdentity26.h' in resolved
        for name in dependencies[path] & identities:""",
        """    display, = [p for p in objects_by_input.values() if p.stem.endswith('-' + DISPLAY)]
    live_recipe = Path(before['live_te_compile_recipe'])
    retained_scene = live_recipe.with_name(live_recipe.name.removesuffix('.command.json'))
    assert retained_scene in ledger and retained_scene not in objects_by_input""":
            """    display = Path(before['refresh_compile_recipe'].removesuffix('.command.json'))
    assert display in ledger and display not in objects_by_input
    old_recipe = Path(before['live_te_compile_recipe'])
    old_scene = old_recipe.with_name(old_recipe.name.removesuffix('.command.json'))
    live_scene = objects_by_input[old_scene]
    live_recipe = live_scene.with_name(live_scene.name + '.command.json')""",
        'dict(before=sha(source / name), after=sha(staged / name))':
            'dict(before=None if name == NEW_HEADER else sha(source / name), after=sha(staged / name))',
    }
    command = data.decode()
    for old, new in edits.items():
        if command.count(old) != 1:
            raise ValueError('The native recipe edit points differ')
        command = command.replace(old, new)
    with TemporaryDirectory(prefix='zorn-screen-probe-sync-') as scratch:
        script = Path(scratch)/'replay.py'
        script.write_text(command)
        subprocess.run([sys.executable,'-B',str(script),str(args.project.resolve()),'--label','v401-screen-probe-sync',
                        '--baseline',str(REPO/'docs/evidence/k80-gpu-v400-sustained-scanout-offline-2026-11-20.json'),
                        '--patch',str(HERE/'kernel.patch')], check=True)


if __name__ == '__main__':
    main()
