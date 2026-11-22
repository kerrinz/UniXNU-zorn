#!/usr/bin/env python3
"""Rebuild the v424 K80 carrier with the exact post-flash native log GPT pins."""

import argparse
import hashlib
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
ORIGINAL = HERE.with_name('ios26-flat-prefix389')/'replay.py'
ORIGINAL_SHA256 = '248bf4d653d57c9b98bf78336b853a0421bb4eaf6eea697127784058afc76634'
BASELINE = REPO/'docs/evidence/k80-gpu-v424-presenter-stage-offline-2026-11-20.json'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('project',type=Path)
    args = parser.parse_args()
    body = ORIGINAL.read_bytes()
    if hashlib.sha256(body).hexdigest() != ORIGINAL_SHA256:
        raise ValueError('The retained native recipe differs')
    edits = {
        'HERE = Path(__file__).resolve().parent': f'HERE = Path({str(ORIGINAL.parent)!r})',
        'EXPECTED_OBJECTS = {DISPLAY,': (
            f'CHECK = Path({str(HERE/"check.py")!r})\n'
            'GPT = "ZornPlatformGptPins26.h"\n'
            "EXPECTED_OBJECTS = {'ZornUiSceneService269',"
        ),
        "patch_stats[0].split('\\t')[-1] != f'{DISPLAY}.cpp'": "patch_stats[0].split('\\t')[-1] != GPT",
        'Expected a patch limited to MiniIOMobileFramebuffer.cpp': 'Expected a patch limited to the native GPT pins',
        '''    subprocess.run(['git', 'apply', '--whitespace=error', patch], cwd=staged, check=True)''':
            '''    log_core, = [Path(path) for path in parent['link_objects'] if path.endswith('-ZornUfsCore26.cpo')]
    log_deps = log_core.with_suffix('.d')
    original_pins, = [Path(word) for word in log_deps.read_text().split() if word.endswith('/' + GPT)]
    assert not (staged / GPT).exists()
    shutil.copyfile(original_pins, staged / GPT)
    subprocess.run(['git', 'apply', '--whitespace=error', patch], cwd=staged, check=True)
    subprocess.run([sys.executable, '-B', str(CHECK), str(log_deps), str(staged / GPT),
                    str(home/'host-tests/native-log-gpt')], check=True)''',
        "changed = {f'{DISPLAY}.cpp',": 'changed = {GPT,',
        '''    for name in sorted(changed):
        exact(source / name, before['changed_sources'][name]['after'])''':
            '''    assert baseline['version'] == 424
    for name in sorted(changed - {GPT}):
        exact(source / name, before['changed_sources'][name]['after'])''',
        '''    def compile_object(path):''':
            '''    assert [path for path, names in dependencies.items() if GPT in names] == [log_core]

    def compile_inputs(path, cwd):
        words = path.with_suffix('.d').read_text().partition(':')[2].split()
        return {(Path(cwd) / word).resolve() for word in words if word != chr(92)}

    def compile_object(path):''',
        '''            assert staged / name in resolved, (name, path)''':
            '''            assert staged / name in resolved, (name, path)
        if path == log_core:
            original_deps = compile_inputs(path, recipe['cwd'])
            actual_deps = compile_inputs(target, cwd)
            expected_deps = {staged / GPT if dep == original_pins else Path(relocate(str(dep))).resolve()
                             for dep in original_deps}
            assert actual_deps == expected_deps, (actual_deps - expected_deps, expected_deps - actual_deps)
            write(home/'native-log-dependencies.json', {str(dep): sha(dep) for dep in sorted(actual_deps)})''',
        '''    display, = [p for p in objects_by_input.values() if p.stem.endswith('-' + DISPLAY)]''':
            '''    refresh_recipe = Path(before['refresh_compile_recipe'])
    display = refresh_recipe.with_name(refresh_recipe.name.removesuffix('.command.json'))
    assert display in ledger and display not in objects_by_input
    assert REFRESH_ARG in read(refresh_recipe)['arguments']''',
        '''    retained_scene = live_recipe.with_name(live_recipe.name.removesuffix('.command.json'))
    assert retained_scene in ledger and retained_scene not in objects_by_input''':
            '''    parent_scene = live_recipe.with_name(live_recipe.name.removesuffix('.command.json'))
    scene = objects_by_input[parent_scene]
    live_recipe = scene.with_name(scene.name + '.command.json')''',
        'aliases.get(str(dep)) for dep in resolved if dep.name == name':
            'aliases.get(str(dep), str(dep)) for dep in resolved if dep.name == name',
        '''changed_sources={name: dict(before=sha(source / name), after=sha(staged / name))''':
            '''changed_sources={name: dict(before=sha(original_pins if name == GPT else source / name),
                                                     after=sha(staged / name))''',
    }
    script = body.decode()
    for old, new in edits.items():
        if script.count(old) != 1:
            raise ValueError(f'The native recipe edit point differs: {old}')
        script = script.replace(old,new)
    with TemporaryDirectory(prefix='zorn-record-gpt-') as scratch:
        generated = Path(scratch)/'replay.py'
        generated.write_text(script)
        subprocess.run([sys.executable,'-B',str(generated),str(args.project.resolve()),
                        '--label','v426-record-gpt','--baseline',str(BASELINE),
                        '--patch',str(HERE/'kernel.patch')],check=True)


if __name__ == '__main__':
    main()
