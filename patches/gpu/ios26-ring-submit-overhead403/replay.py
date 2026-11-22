#!/usr/bin/env python3
"""Rebuild the K80 command publication and diagnostic snapshot on the exact v401 release."""

import argparse
import hashlib
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
BASE = REPO/'docs/evidence/k80-gpu-v401-screen-probe-sync-offline-2026-11-20.json'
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
        'EXPECTED_OBJECTS = {DISPLAY,': '''UNITS = {'ZornGen7HostRing26': 'ZornGen7HostRing26.cpp',
         'NativeAdrenoRing': 'direct-ring/NativeAdrenoRing.cpp'}
CHECK = Path(''' + repr(str(HERE/'check.py')) + ''')
EXPECTED_OBJECTS = {*UNITS, 'ZornUiSceneService269',''',
        r'''    if len(patch_stats) != 1 or patch_stats[0].split('\t')[-1] != f'{DISPLAY}.cpp':
        raise ValueError('Expected a patch limited to MiniIOMobileFramebuffer.cpp')''':
            r'''    if {line.split('\t')[-1] for line in patch_stats} != set(UNITS.values()):
        raise ValueError('Expected changes to the two ring implementation files')''',
        '''    changed = {f'{DISPLAY}.cpp', 'ZornUsbCdc26.c', 'ZornUfsOwner26.cpp',
               *(f'record-identity/{name}' for name in identities)}
    for name in sorted(changed):
        exact(source / name, before['changed_sources'][name]['after'])''':
            '''    assert baseline['version'] == 401
    changed = {*UNITS.values(), 'ZornUsbCdc26.c', 'ZornUfsOwner26.cpp',
               *(f'record-identity/{name}' for name in identities)}
    for name in sorted(changed - set(UNITS.values())):
        exact(source / name, before['changed_sources'][name]['after'])
    subprocess.run([sys.executable, '-B', str(CHECK), str(project), str(source),
                    str(staged), str(home / 'host-tests/ring')], check=True)''',
        '''    def relocate(text):
        return text.replace(str(source), str(staged))''':
            '''    prior_sources = {}
    inherited = {}
    for path in dependencies:
        name = path.stem.split('-', 1)[1]
        if name not in UNITS:
            continue
        unit = Path(UNITS[name])
        tokens = {Path(token) for token in path.with_suffix('.d').read_text().split()}
        compiled, = [dep for dep in tokens if dep.name == unit.name]
        origin = compiled.parents[len(unit.parts) - 1]
        assert compiled.relative_to(origin) == unit and origin.name == 'source'
        prior_sources[path] = origin
        for dep in sorted(p for p in tokens if p.is_relative_to(origin)):
            relative = dep.relative_to(origin)
            digest = sha(dep)
            exact(source / relative, digest)
            if relative != unit:
                exact(staged / relative, digest)
            inherited[str(dep)] = digest
    write(home / 'prior-ring-inputs.json', inherited)''',
        '''    def compile_object(path):
        original''':
            '''    def compile_object(path):
        def relocate(text):
            if path in prior_sources:
                text = text.replace(str(prior_sources[path]), str(staged))
            return text.replace(str(source), str(staged))

        original''',
        '''        for name in dependencies[path] - identities:''':
            '''        if path in prior_sources:
            assert not any(dep.is_relative_to(prior_sources[path]) for dep in resolved)
        for name in dependencies[path] - identities:''',
        'aliases.get(str(dep)) for dep in resolved if dep.name == name':
            'aliases.get(str(dep), str(dep)) for dep in resolved if dep.name == name',
        '''            assert staged / name in resolved, (name, path)''':
            '''            relative = next((n for n in changed if Path(n).name == name), name)
            assert staged / relative in resolved, (name, path)''',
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
    with TemporaryDirectory(prefix='zorn-ring-submit-overhead-') as scratch:
        script = Path(scratch)/'replay.py'
        script.write_text(command)
        subprocess.run([sys.executable, '-B', str(script), str(args.project.resolve()), '--label',
                        'v403-ring-submit-overhead', '--baseline', str(BASE), '--patch', str(HERE/'kernel.patch')], check=True)


if __name__ == '__main__':
    main()
