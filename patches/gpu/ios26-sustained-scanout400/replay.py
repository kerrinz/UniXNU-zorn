#!/usr/bin/env python3
"""Recompile both display owners and the CDC caller against the sustained session."""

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
    source = original.read_bytes()
    if hashlib.sha256(source).hexdigest() != ORIGINAL_SHA256:
        raise ValueError('The retained display build recipe differs')
    edits = {
        'HERE = Path(__file__).resolve().parent': f'HERE = Path({str(original.parent)!r})',
        'EXPECTED_OBJECTS = {DISPLAY,': '''NEW_HEADER = 'ZornSustainedScanout400.h'
SCENE = 'ZornUiSceneService269'
BOARD = 'ZornGen7DarwinBoardOwner'
TARGETS = {f'{DISPLAY}.cpp', f'{SCENE}.cpp', f'{BOARD}.cpp', 'ZornGopLiveSession348.h', 'ZornUfsOwner26.cpp',
           'arc-runtime/ZornDisplayRegisterResources324.inc', NEW_HEADER}
EXPECTED_OBJECTS = {DISPLAY, SCENE, BOARD,''',
        r"""    if len(patch_stats) != 1 or patch_stats[0].split('\t')[-1] != f'{DISPLAY}.cpp':
        raise ValueError('Expected a patch limited to MiniIOMobileFramebuffer.cpp')""":
            r"""    if len(patch_stats) != len(TARGETS) or {line.split('\t')[-1] for line in patch_stats} != TARGETS:
        raise ValueError('Unexpected sustained-scanout patch files')""",
        """    changed = {f'{DISPLAY}.cpp', 'ZornUsbCdc26.c', 'ZornUfsOwner26.cpp',
               *(f'record-identity/{name}' for name in identities)}
    for name in sorted(changed):
        exact(source / name, before['changed_sources'][name]['after'])""":
            """    changed = TARGETS | {'ZornUsbCdc26.c', *(f'record-identity/{name}' for name in identities)}
    assert baseline['version'] == 399 and not (source / NEW_HEADER).exists()
    for name in sorted(changed & before['changed_sources'].keys()):
        exact(source / name, before['changed_sources'][name]['after'])""",
        """    def relocate(text):
        return text.replace(str(source), str(staged))

    def compile_object(path):""":
            """    prior_roots = {}
    inherited_inputs = {}
    for path in dependencies:
        name = path.stem.split('-', 1)[1]
        if name not in {SCENE, BOARD}:
            continue
        dep = path.with_suffix('.d')
        resolved = {Path(word) for word in dep.read_text().split()}
        unit, = [item for item in resolved if item.name == f'{name}.cpp']
        prior_root = prior_roots[path] = unit.parent
        closure = {}
        for item in sorted(resolved):
            if not item.is_relative_to(prior_root):
                continue
            relative = item.relative_to(prior_root)
            sha_before = sha(item)
            exact(source / relative, sha_before)
            if str(relative) not in TARGETS:
                exact(staged / relative, sha_before)
            closure[str(item)] = sha_before
        assert len(closure) >= 20
        inherited_inputs[name] = dict(depfile=str(dep), object=str(path), sha256=closure)
    write(home / 'inherited-display-inputs.json', inherited_inputs)

    def compile_object(path):
        def relocate(text):
            text = text.replace(str(source), str(staged))
            if path in prior_roots:
                text = text.replace(str(prior_roots[path]), str(staged))
            return text
""",
        """        for name in dependencies[path] - identities:
            assert staged / name in resolved, (name, path)""":
            """        for name in dependencies[path] - identities:
            relative = 'arc-runtime/' + name if name == 'ZornDisplayRegisterResources324.inc' else name
            assert staged / relative in resolved, (name, path)
        if path.stem.split('-', 1)[1] in {BOARD, SCENE, DISPLAY, 'ZornUfsOwner26'}:
            assert staged / NEW_HEADER in resolved""",
        """    live_recipe = Path(before['live_te_compile_recipe'])
    retained_scene = live_recipe.with_name(live_recipe.name.removesuffix('.command.json'))
    assert retained_scene in ledger and retained_scene not in objects_by_input""":
            """    old_recipe = Path(before['live_te_compile_recipe'])
    updated_scene = objects_by_input[old_recipe.with_name(old_recipe.name.removesuffix('.command.json'))]
    live_recipe = updated_scene.with_name(updated_scene.name + '.command.json')""",
        'dict(before=sha(source / name), after=sha(staged / name))':
            'dict(before=None if name == NEW_HEADER else sha(source / name), after=sha(staged / name))',
    }
    command = source.decode()
    for old, new in edits.items():
        if command.count(old) != 1:
            raise ValueError('An expected edit point in the display build recipe differs')
        command = command.replace(old, new)
    with TemporaryDirectory(prefix='zorn-sustained-scanout-') as tmp:
        replay = Path(tmp)/'replay.py'
        replay.write_text(command)
        subprocess.run([sys.executable, '-B', str(replay), str(args.project.resolve()),
                        '--label', 'v400-sustained-scanout', '--baseline',
                        str(REPO/'docs/evidence/k80-gpu-v399-shared-flat-prefix-offline-2026-11-20.json'),
                        '--patch', str(HERE/'candidate.patch')], check=True)


if __name__ == '__main__':
    main()
