#!/usr/bin/env python3
"""Rebuild the display and scene users of the live-scanout flush callback."""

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
    original = HERE.with_name('ios26-flat-prefix389') / 'replay.py'
    template = original.read_bytes()
    if hashlib.sha256(template).hexdigest() != ORIGINAL_SHA256:
        raise ValueError('The retained display replay differs from the reviewed input')
    edits = {
        'HERE = Path(__file__).resolve().parent': f'HERE = Path({str(original.parent)!r})',
        'EXPECTED_OBJECTS = {DISPLAY,': '''SCENE = 'ZornUiSceneService269'
TARGETS = {f'{DISPLAY}.cpp', f'{SCENE}.cpp', 'ZornGopLiveSession348.h',
           'ZornScanoutLive348.h', 'ZornDpuAutoRefreshTransfer340.h'}
EXPECTED_OBJECTS = {DISPLAY, SCENE,''',
        r"""    if len(patch_stats) != 1 or patch_stats[0].split('\t')[-1] != f'{DISPLAY}.cpp':
        raise ValueError('Expected a patch limited to MiniIOMobileFramebuffer.cpp')""":
            r"""    if len(patch_stats) != len(TARGETS) or {line.split('\t')[-1] for line in patch_stats} != TARGETS:
        raise ValueError('The live-scanout patch file set differs')""",
        """    changed = {f'{DISPLAY}.cpp', 'ZornUsbCdc26.c', 'ZornUfsOwner26.cpp',
               *(f'record-identity/{name}' for name in identities)}
    for name in sorted(changed):
        exact(source / name, before['changed_sources'][name]['after'])""":
            """    changed = TARGETS | {'ZornUsbCdc26.c', 'ZornUfsOwner26.cpp',
                         *(f'record-identity/{name}' for name in identities)}
    for name in sorted(changed - (TARGETS - {f'{DISPLAY}.cpp'})):
        exact(source / name, before['changed_sources'][name]['after'])
    assert baseline['version'] == 395
    prior_scene_recipe = Path(before['live_te_compile_recipe'])
    prior_object = prior_scene_recipe.with_name(prior_scene_recipe.name.removesuffix('.command.json'))
    exact(prior_object, parent['link_objects'][str(prior_object)])
    prior_depfile = prior_object.with_suffix('.d')
    prior_inputs = {Path(word) for word in prior_depfile.read_text().split()}
    prior_cpp, = [path for path in prior_inputs if path.name == f'{SCENE}.cpp']
    moved = {}
    for old in sorted(path for path in prior_inputs if path.is_relative_to(prior_cpp.parent)):
        relative = old.relative_to(prior_cpp.parent)
        digest = sha(old)
        exact(source / relative, digest)
        if str(relative) not in TARGETS:
            exact(staged / relative, digest)
        moved[str(old)] = digest
    assert TARGETS - {f'{DISPLAY}.cpp'} <= {Path(path).name for path in moved}
    write(home / 'inherited-scene-inputs.json', dict(previous_object=str(prior_object),
          previous_depfile=str(prior_depfile), previous_scene_recipe=str(prior_scene_recipe),
          previous_scene_recipe_sha256=sha(prior_scene_recipe), inherited_inputs=moved))""",
        """    def relocate(text):
        return text.replace(str(source), str(staged))

    def compile_object(path):""":
            """    def compile_object(path):
        def relocate(text):
            text = text.replace(str(source), str(staged))
            if path == prior_object:
                text = text.replace(str(prior_cpp.parent), str(staged))
            return text
""",
        """    live_recipe = Path(before['live_te_compile_recipe'])
    retained_scene = live_recipe.with_name(live_recipe.name.removesuffix('.command.json'))
    assert retained_scene in ledger and retained_scene not in objects_by_input
    assert '-DZORN_SCANOUT_TEST_TE=1' in read(live_recipe)['arguments']""":
            """    changed_scene = objects_by_input[prior_object]
    live_recipe = changed_scene.with_name(changed_scene.name + '.command.json')
    assert '-DZORN_SCANOUT_TEST_TE=1' in read(live_recipe)['arguments']""",
    }
    command = template.decode()
    for old, new in edits.items():
        if command.count(old) != 1:
            raise ValueError('An expected edit point in the display replay differs')
        command = command.replace(old, new)
    with TemporaryDirectory(prefix='zorn-dsi-successor-') as scratch:
        replay = Path(scratch) / 'replay.py'
        replay.write_text(command)
        subprocess.run([sys.executable, '-B', str(replay), str(args.project.resolve()),
                        '--label', 'v396-dsi-queued-successor', '--baseline',
                        str(REPO / 'docs/evidence/k80-gpu-v395-display-writer-wake-offline-2026-11-20.json'),
                        '--patch', str(HERE / 'candidate.patch')], check=True)


if __name__ == '__main__':
    main()
