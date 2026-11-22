#!/usr/bin/env python3
"""Replay the K80 staged-source CDC on the exact v407 native inputs."""

import argparse
import hashlib
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
BASE = REPO/'docs/evidence/k80-gpu-v407-scaled-source-staging-offline-2026-11-20.json'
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
        'EXPECTED_OBJECTS = {DISPLAY,': "NEW_HEADER = 'ZornScaledStageTrace408.h'\n"
                                      "EXPECTED_OBJECTS = {DISPLAY, 'ZornUiSceneService269',",
        r"""    if len(patch_stats) != 1 or patch_stats[0].split('\t')[-1] != f'{DISPLAY}.cpp':
        raise ValueError('Expected a patch limited to MiniIOMobileFramebuffer.cpp')""":
            r"""    if {line.split('\t')[-1] for line in patch_stats} != {f'{DISPLAY}.cpp', 'ZornUfsOwner26.cpp', NEW_HEADER}:
        raise ValueError('Expected the two stage producer units and their shared header')""",
        "    changed = {f'{DISPLAY}.cpp', 'ZornUsbCdc26.c', 'ZornUfsOwner26.cpp',":
            "    changed = {f'{DISPLAY}.cpp', NEW_HEADER, 'ZornUsbCdc26.c', 'ZornUfsOwner26.cpp',",
        "dict(before=sha(source / name), after=sha(staged / name))":
            "dict(before=None if name == NEW_HEADER else sha(source / name), after=sha(staged / name))",
        "        for name in dependencies[path] - identities:":
            "        if path.stem.split('-', 1)[1] in {DISPLAY, 'ZornUfsOwner26'}:\n"
            "            assert staged / NEW_HEADER in resolved\n        for name in dependencies[path] - identities:",
        '    for name in sorted(changed):\n        exact(source / name, before[\'changed_sources\'][name][\'after\'])':
            '''    assert baseline['version'] == 407 and not (source / NEW_HEADER).exists()
    for name in sorted(changed - {f'{DISPLAY}.cpp',NEW_HEADER}):
        exact(source / name, before['changed_sources'][name]['after'])''',
        '''    def relocate(text):
        return text.replace(str(source), str(staged))''':
            '''    old_recipe = Path(before['refresh_compile_recipe'])
    old_display = old_recipe.with_name(old_recipe.name.removesuffix('.command.json'))
    assert old_display in dependencies
    filename = f'{DISPLAY}.cpp'
    previous_file, = [Path(p) for p in old_display.with_suffix('.d').read_text().split() if p.endswith('/' + filename)]
    display_root = previous_file.parent
    prior_inputs = {}
    for dep in map(Path, old_display.with_suffix('.d').read_text().split()):
        if dep.is_relative_to(display_root):
            relative = dep.relative_to(display_root)
            prior_inputs[str(dep)] = sha(dep)
            exact(source / relative, prior_inputs[str(dep)])
            if dep != previous_file:
                exact(staged / relative, prior_inputs[str(dep)])
    write(home/'prior-display-inputs.json', prior_inputs)''',
        '''    def compile_object(path):
        original''':
            '''    def compile_object(path):
        def relocate(text):
            if path == old_display:
                text = text.replace(str(display_root), str(staged))
            return text.replace(str(source), str(staged))

        original''',
        'aliases.get(str(dep)) for dep in resolved if dep.name == name':
            'aliases.get(str(dep), str(dep)) for dep in resolved if dep.name == name',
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
    with TemporaryDirectory(prefix='zorn-staging-cdc-') as scratch:
        script = Path(scratch)/'replay.py'
        script.write_text(command)
        subprocess.run([sys.executable, '-B', str(script), str(args.project.resolve()), '--label',
                        'v408-staging-cdc', '--baseline', str(BASE), '--patch', str(HERE/'kernel.patch')], check=True)


if __name__ == '__main__':
    main()
