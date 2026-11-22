#!/usr/bin/env python3
"""Link and pack the v425 issuer change against the exact v424 native inputs."""

import argparse
import hashlib
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


HERE = Path(__file__).resolve().parent
BASE = HERE.parents[2]/'docs/evidence/k80-gpu-v424-presenter-stage-offline-2026-11-20.json'
ORIGINAL = HERE.with_name('ios26-flat-prefix389')/'replay.py'
ORIGINAL_SHA256 = '248bf4d653d57c9b98bf78336b853a0421bb4eaf6eea697127784058afc76634'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('project', type=Path)
    args = parser.parse_args()
    body = ORIGINAL.read_bytes()
    if hashlib.sha256(body).hexdigest() != ORIGINAL_SHA256:
        raise ValueError('The retained native recipe differs')
    replacements = {
        'HERE = Path(__file__).resolve().parent': f'HERE = Path({str(ORIGINAL.parent)!r})',
        'EXPECTED_OBJECTS = {DISPLAY,': (
            f'CHECK = Path({str(HERE/"check.py")!r})\n'
            'ISSUER = "ZornGen7HostRing26.cpp"\n'
            "EXPECTED_OBJECTS = {Path(ISSUER).stem, 'ZornUiSceneService269',"
        ),
        "patch_stats[0].split('\\t')[-1] != f'{DISPLAY}.cpp'": "patch_stats[0].split('\\t')[-1] != ISSUER",
        'Expected a patch limited to MiniIOMobileFramebuffer.cpp': 'Expected a patch limited to ZornGen7HostRing26.cpp',
        "changed = {f'{DISPLAY}.cpp',": 'changed = {ISSUER,',
        '''    for name in sorted(changed):
        exact(source / name, before['changed_sources'][name]['after'])''':
            '''    assert baseline['version'] == 424
    for name in sorted(changed - {ISSUER}):
        exact(source / name, before['changed_sources'][name]['after'])''',
        '''    def relocate(text):
        return text.replace(str(source), str(staged))''':
            '''    host_ring, = [path for path, names in dependencies.items() if ISSUER in names]

    def compile_inputs(obj, cwd):
        words = obj.with_suffix('.d').read_text().partition(':')[2].split()
        return {(Path(cwd) / word).resolve() for word in words if word != chr(92)}

    original_cwd = read(host_ring.with_name(host_ring.name + '.command.json'))['cwd']
    previous = {path: sha(path) for path in compile_inputs(host_ring, original_cwd)}
    previous_issuer, = [path for path in previous if path.name == ISSUER]
    exact(source / ISSUER, previous[previous_issuer])
    write(home/'prior-issuer-inputs.json', {str(path): digest for path,digest in sorted(previous.items())})
    subprocess.run([sys.executable, '-B', str(CHECK), str(source.parent), str(staged),
                    str(home/'host-tests/presenter-issuer')], check=True)

    def relocate(text):
        return text.replace(str(source), str(staged))''',
        '''        expected_refresh = [REFRESH_ARG]''':
            '''        if path == host_ring:
            assert str(previous_issuer) in args
            overlay = objects / 'presenter-issuer-source.vfs.json'
            write(overlay, {'version': 0, 'use-external-names': False,
                            'roots': [{'type': 'file', 'name': str(previous_issuer),
                                       'external-contents': str(staged / ISSUER)}]})
            args.extend(['-ivfsoverlay', str(overlay)])
        expected_refresh = [REFRESH_ARG]''',
        '''        for name in dependencies[path] - identities:
            assert staged / name in resolved, (name, path)''':
            '''        for name in dependencies[path] - identities:
            assert (previous_issuer if name == ISSUER else staged / name) in resolved, (name, path)
        if path == host_ring:
            actual = {dep: sha(dep) for dep in compile_inputs(target, cwd)}
            assert actual == previous
            write(home/'recompiled-issuer-inputs.json',
                  {str(dep): sha(staged / ISSUER) if dep == previous_issuer else digest
                   for dep,digest in sorted(actual.items())})''',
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
    }
    rebuilt = body.decode()
    for old, new in replacements.items():
        if rebuilt.count(old) != 1:
            raise ValueError(f'The native recipe edit point differs: {old}')
        rebuilt = rebuilt.replace(old, new)
    with TemporaryDirectory(prefix='zorn-presenter-issuer-') as scratch:
        generated = Path(scratch)/'replay.py'
        generated.write_text(rebuilt)
        subprocess.run([sys.executable, '-B', str(generated), str(args.project.resolve()),
                        '--label', 'v425-presenter-issuer', '--baseline', str(BASE),
                        '--patch', str(HERE/'kernel.patch')], check=True)


if __name__ == '__main__':
    main()
