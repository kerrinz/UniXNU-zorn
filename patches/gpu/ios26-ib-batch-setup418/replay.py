#!/usr/bin/env python3
"""Build the K80 direct-ring batch optimization on the exact v417 release inputs."""
import argparse
import hashlib
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
BASE = REPO/'docs/evidence/k80-gpu-v417-flat-span-stores-offline-2026-11-20.json'
RECIPE_SHA256 = '248bf4d653d57c9b98bf78336b853a0421bb4eaf6eea697127784058afc76634'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('project', type=Path)
    args = parser.parse_args()
    original = HERE.with_name('ios26-flat-prefix389')/'replay.py'
    body = original.read_bytes()
    if hashlib.sha256(body).hexdigest() != RECIPE_SHA256:
        raise ValueError('The retained native recipe differs')
    changes = {
        'HERE = Path(__file__).resolve().parent': f'HERE = Path({str(original.parent)!r})',
        'EXPECTED_OBJECTS = {DISPLAY,': '''SUBMIT = 'direct-runtime/ZornGen7DirectSubmit26.cpp'
CHECK = Path(''' + repr(str(HERE/'check.py')) + ''')
EXPECTED_OBJECTS = {Path(SUBMIT).stem, 'ZornUiSceneService269',''',
        '''if len(patch_stats) != 1 or patch_stats[0].split('\\t')[-1] != f'{DISPLAY}.cpp':
        raise ValueError('Expected a patch limited to MiniIOMobileFramebuffer.cpp')''':
            '''if len(patch_stats) != 1 or patch_stats[0].split('\\t')[-1] != SUBMIT:
        raise ValueError('Expected a patch limited to direct-ring submit')''',
        '''    changed = {f'{DISPLAY}.cpp', 'ZornUsbCdc26.c', 'ZornUfsOwner26.cpp',''':
            '''    changed = {SUBMIT, 'ZornUsbCdc26.c', 'ZornUfsOwner26.cpp',''',
        '''    for name in sorted(changed):
        exact(source / name, before['changed_sources'][name]['after'])''':
            '''    assert baseline['version'] == 417
    for name in sorted(changed - {SUBMIT}):
        exact(source / name, before['changed_sources'][name]['after'])''',
        '''    def relocate(text):
        return text.replace(str(source), str(staged))

    def compile_object(path):
        original''':
            '''    submit, = [path for path in dependencies if path.stem.endswith('-' + Path(SUBMIT).stem)]
    def source_deps(obj):
        recipe = read(obj.with_name(obj.name + '.command.json'))
        cwd = Path(recipe['cwd'])
        words = obj.with_suffix('.d').read_text().partition(':')[2].split()
        return {(cwd / word).resolve() for word in words if word != chr(92)}

    prior_deps = source_deps(submit)
    submit_input, = [path for path in prior_deps if str(path).endswith('/' + SUBMIT)]
    submit_root = submit_input.parents[1]
    for dep in sorted(prior_deps):
        if dep.is_relative_to(submit_root):
            relative = dep.relative_to(submit_root)
            exact(source / relative, sha(dep))
            if dep != submit_input:
                exact(staged / relative, sha(dep))
    write(home/'prior-submit-inputs.json', {str(dep): sha(dep) for dep in sorted(prior_deps)})
    subprocess.run([sys.executable, '-B', str(CHECK), str(source.parent), str(staged),
                    str(home/'host-tests/submit-setup')], check=True)

    def compile_object(path):
        def relocate(text):
            if path == submit:
                text = text.replace(str(submit_root), str(staged))
            return text.replace(str(source), str(staged))

        original''',
        '''            assert staged / name in resolved, (name, path)''':
            '''            relative = SUBMIT if name == Path(SUBMIT).name else name
            assert staged / relative in resolved, (name, path)''',
        '''aliases.get(str(dep)) for dep in resolved if dep.name == name''':
            '''aliases.get(str(dep), str(dep)) for dep in resolved if dep.name == name''',
        '''        return target''':
            '''        if path == submit:
            actual_inputs = source_deps(target)
            expected_inputs = {Path(relocate(str(dep))).resolve() for dep in prior_deps}
            assert actual_inputs == expected_inputs, (actual_inputs - expected_inputs, expected_inputs - actual_inputs)
            write(home/'recompiled-submit-inputs.json', {str(dep): sha(dep) for dep in sorted(actual_inputs)})
        return target''',
        '''    display, = [p for p in objects_by_input.values() if p.stem.endswith('-' + DISPLAY)]''':
            '''    refresh = Path(before['refresh_compile_recipe'])
    display = refresh.with_name(refresh.name.removesuffix('.command.json'))
    assert display in ledger and display not in objects_by_input
    assert REFRESH_ARG in read(refresh)['arguments']''',
        '''    retained_scene = live_recipe.with_name(live_recipe.name.removesuffix('.command.json'))
    assert retained_scene in ledger and retained_scene not in objects_by_input''':
            '''    parent_scene = live_recipe.with_name(live_recipe.name.removesuffix('.command.json'))
    live_recipe = objects_by_input[parent_scene].with_name(parent_scene.name + '.command.json')''',
    }
    script = body.decode()
    for old, new in changes.items():
        if script.count(old) != 1:
            raise ValueError('The native recipe edit points differ')
        script = script.replace(old, new)
    with TemporaryDirectory(prefix='zorn-ib-batch-setup-') as scratch:
        generated = Path(scratch)/'replay.py'
        generated.write_text(script)
        subprocess.run([sys.executable, '-B', str(generated), str(args.project.resolve()), '--label',
                        'v418-ib-batch-setup', '--baseline', str(BASE), '--patch', str(HERE/'kernel.patch')], check=True)


if __name__ == '__main__':
    main()
