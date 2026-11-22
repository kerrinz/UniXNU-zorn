#!/usr/bin/env python3
"""Rebuild a K80 23G90 release with the guarded-map provider prerequisite enabled."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import re
from pathlib import Path
import runpy
import shutil
import subprocess
import sys
from types import SimpleNamespace
from uuid import uuid4


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
BASE = REPO / 'docs/evidence/k80-gpu-v428-gmu-startup-status-offline-2026-11-20.json'
PROFILE = 'ios-26.6.2-23G90'
REFRESH_ARG = '-DZORN_IOS26_FB_DEFAULT_HZ=120'
DISPLAY = 'MiniIOMobileFramebuffer'
OWNER = "ZornGen7NativeBoardStage26.cpp"
UFS = "ZornUfsOwner26.cpp"
EXPECTED_OBJECTS = {'ZornUiSceneService269', 'houji_recovery26', 'ZornUfsOwner26', 'ZornUfsCore26',
                    'ZornHfsRoot26', 'ZornPlatformRecordStart26', 'ZornUsbCdc26', 'ZornGen7NativeBoardStage26'}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('project', type=Path)
    parser.add_argument('--baseline', type=Path, default=BASE)
    parser.add_argument('--patch', type=Path, default=HERE / 'candidate.patch')
    parser.add_argument('--label', default='v429-guarded-map-provider')
    args = parser.parse_args()
    if not re.fullmatch(r'v[0-9]+-[a-z0-9-]+', args.label):
        parser.error('Expected a build label of the form vNNN-feature')
    project = args.project.resolve()
    assert project / 'UniXNU-zorn' == REPO
    release = SimpleNamespace(**runpy.run_path(str(REPO / 'scripts/build-ios26-release.py')))
    prior = runpy.run_path(str(HERE.with_name('ios26-scanout-partial-seed385') / 'replay.py'))
    read, write, sha, exact = release.read_json, release.write_json, release.sha256, release.require_hash
    baseline = read(args.baseline.resolve())
    patch = args.patch.resolve()
    patch_stats = subprocess.check_output(['git', 'apply', '--numstat', patch], text=True).splitlines()
    if len(patch_stats) != 1 or patch_stats[0].split('\t')[-1] != OWNER:
        raise ValueError('Expected a patch limited to the linked provider claim owner')

    def pinned(role):
        row = baseline[role]
        return exact(Path(row['path']), row['sha256'])

    verified = read(pinned('verify_result'))
    before = read(pinned('source_binding'))
    parent_receipt = pinned('link_receipt')
    parent_manifest = pinned('package_manifest')
    parent = read(parent_receipt)
    link = read(pinned('link_command'))
    oldtag = baseline['boot_tag']
    assert oldtag == verified['boot_tag'] == before['boot_tag'] and before['live_te'] == 1
    assert verified['package_sha256'] == sha(parent_manifest)
    assert parent['kernel_sha256'] == sha(pinned('kernel'))
    assert parent['inputs_sha256'] == sha(pinned('source_binding'))
    assert parent['cpu_page_bytes'] == 16384 and parent['objects'] == 1400
    source = Path(verified['source'])
    tag = uuid4().hex
    home = pinned('verify_result').parent.parent / f'k80-gpu-{args.label}-{tag}'
    staged, objects = home / 'source', home / 'objects'
    work = home / 'release' / PROFILE / 'zorn_ios26'
    objects.mkdir(parents=True)
    print(home, flush=True)
    subprocess.run(['/bin/cp', '-cR', source, staged], check=True)
    inherited_owner, = [Path(word) for name in parent['link_objects']
                       if name.endswith('-ZornGen7NativeBoardStage26.cpo')
                       for word in Path(name).with_suffix('.d').read_text().split()
                       if word.endswith('/' + OWNER)]
    exact(inherited_owner, 'ab8dd8eaefe50a76fbc82f31b0ecf31b6d82760a87da383773828a3fdc357b69')
    overlay_dir = staged / 'board-override'
    overlay_dir.mkdir()
    patched_owner = overlay_dir / OWNER
    with patched_owner.open('xb') as stream:
        stream.write(inherited_owner.read_bytes())
    identities = set(prior['IDENTITIES'])
    changed = {OWNER, UFS, 'ZornUsbCdc26.c', *(f'record-identity/{name}' for name in identities)}
    assert baseline['version'] == 428
    for name in sorted(changed - {OWNER}):
        exact(source / name, before['changed_sources'][name]['after'])
    subprocess.run(['git', 'apply', '--whitespace=error', patch], cwd=overlay_dir, check=True)
    subprocess.run(['git', 'apply', '--reverse', '--check', patch], cwd=overlay_dir, check=True)
    for name in identities:
        prior['replace'](staged / 'record-identity' / name, prior['wire'](oldtag), prior['wire'](tag), 1)
    prior['replace'](staged / 'ZornUsbCdc26.c', oldtag[:12].upper(), tag[:12].upper(), 1)
    prior['replace'](staged / 'ZornUfsOwner26.cpp', oldtag, tag, 2)

    ledger = {Path(name): digest for name, digest in parent['link_objects'].items()}
    assert len(ledger) == 1400
    wanted = {Path(name).name for name in changed}
    dependencies = {}
    for path, digest in ledger.items():
        exact(path, digest)
        dep = path.with_suffix('.d')
        if dep.is_file():
            matches = {Path(word).name for word in dep.read_text().split()} & wanted
            if matches:
                dependencies[path] = matches
    assert len(dependencies) == len(EXPECTED_OBJECTS)
    assert {path.stem.split('-', 1)[1] for path in dependencies} == EXPECTED_OBJECTS

    def relocate(text):
        return text.replace(str(source), str(staged))

    def compile_inputs(path, cwd):
        words = path.with_suffix('.d').read_text().partition(':')[2].split()
        return {(Path(cwd) / word).resolve() for word in words if word != chr(92)}

    def compile_object(path):
        original = path.with_name(path.name + '.command.json')
        recipe = read(original)
        args = [relocate(arg) for arg in recipe['arguments']]
        if OWNER in dependencies[path]:
            assert args.count(str(inherited_owner)) == 1
            args[args.index(str(inherited_owner))] = str(patched_owner)
            args[1:1] = ['-iquote', str(inherited_owner.parent)]
        target = objects / path.name
        release.new_output_paths(args, target)
        aliases = {}
        for index, flag in enumerate(args[:-1]):
            if flag == '-ivfsoverlay':
                overlay = objects / f'{path.name}.{index}.vfs.json'
                overlay.write_text(relocate(Path(args[index + 1]).read_text()))
                args[index + 1] = str(overlay)
                aliases.update({row['name']: row['external-contents'] for row in read(overlay)['roots']
                                if row['type'] == 'file' and Path(row['name']).name in identities})
        expected_refresh = [REFRESH_ARG] if path.stem.endswith('-' + DISPLAY) else []
        assert [arg for arg in args if arg.startswith('-DZORN_IOS26_FB_DEFAULT_HZ=')] == expected_refresh
        cwd = relocate(recipe['cwd'])
        write(target.with_name(target.name + '.command.json'),
              dict(arguments=args, cwd=cwd, prior_recipe=str(original), prior_recipe_sha256=sha(original)))
        release.checked(args, cwd=cwd, log=target.with_suffix('.log'))
        resolved = {Path(token) for token in target.with_suffix('.d').read_text().split()}
        for name in dependencies[path] - identities:
            assert (patched_owner if name == OWNER else staged / name) in resolved, (name, path)
        if OWNER in dependencies[path]:
            expected = (compile_inputs(path, recipe['cwd']) - {inherited_owner}) | {patched_owner}
            actual = compile_inputs(target, cwd)
            assert actual == expected, (actual - expected, expected - actual)
            write(home / 'native-board-dependencies.json', {str(dep): sha(dep) for dep in sorted(actual)})
        for name in dependencies[path] & identities:
            assert {aliases.get(str(dep), str(dep)) for dep in resolved if dep.name == name} == {
                str(staged / 'record-identity' / name)}
        return target

    with ThreadPoolExecutor(max_workers=4) as pool:
        objects_by_input = dict(zip(dependencies, pool.map(compile_object, dependencies), strict=True))
    refresh_recipe = Path(before['refresh_compile_recipe'])
    display = refresh_recipe.with_name(refresh_recipe.name.removesuffix('.command.json'))
    assert display in ledger and display not in objects_by_input
    assert REFRESH_ARG in read(refresh_recipe)['arguments']
    live_recipe = Path(before['live_te_compile_recipe'])
    parent_scene = live_recipe.with_name(live_recipe.name.removesuffix('.command.json'))
    scene = objects_by_input[parent_scene]
    live_recipe = scene.with_name(scene.name + '.command.json')
    assert '-DZORN_SCANOUT_TEST_TE=1' in read(live_recipe)['arguments']
    bindings = home / 'inputs.json'
    write(bindings, dict(boot_tag=tag, previous_boot_tag=oldtag, live_te=1, mode_default_hz=120, device_ready=False,
                         live_te_compile_recipe=str(live_recipe), refresh_compile_recipe=str(display) + '.command.json',
                         baseline_version=baseline['version'],
                         parent_release_sha256=sha(parent_manifest), parent_native_receipt_sha256=sha(parent_receipt),
                         candidate_patch_sha256=sha(patch), affected_dependencies=len(dependencies),
                         changed_sources={name: dict(before=sha(inherited_owner if name == OWNER else source / name),
                                                     after=sha(patched_owner if name == OWNER else staged / name))
                                          for name in sorted(changed)},
                         recompiled={str(p): sha(p) for p in objects_by_input.values()}))
    filelist_index = link.index('-filelist') + 1
    old_list = [Path(line) for line in Path(link[filelist_index]).read_text().splitlines()]
    direct = [Path(arg) for arg in link if Path(arg) in ledger]
    assert len(old_list) + len(direct) == len(ledger) and set(old_list + direct) == ledger.keys()
    new_list = home / 'link.filelist'
    new_list.write_text(''.join(f'{objects_by_input.get(p, p)}\n' for p in old_list))
    link = [str(objects_by_input.get(Path(arg), arg)) for arg in link]
    link[filelist_index] = str(new_list)
    kernel = work / 'kernel/kernel.macho'
    kernel.parent.mkdir(parents=True)
    link[link.index('-o') + 1] = str(kernel)
    write(home / 'link-command.json', link)
    release.checked(link, cwd=home, log=home / 'link.log')
    # The linked kernel headers are release metadata. The linker rejects
    # unresolved references, and nm checks the generated symbol table.
    with kernel.open('rb') as file:
        assert file.read(16).hex() == 'cffaedfe0c000001020000c002000000'
    assert not subprocess.check_output(['xcrun', 'nm', '-u', kernel]).strip()
    receipt = work / 'kernel/native-inputs.json'
    write(receipt, dict(kernel_sha256=sha(kernel), compile_level='incremental', cpu_page_bytes=16384,
                        profile=PROFILE, objects=len(ledger), undefined_symbols=0,
                        recompiled=len(dependencies), retained=len(ledger) - len(dependencies),
                        inputs_sha256=sha(bindings), device_ready=False,
                        link_objects={str(objects_by_input.get(p, p)): sha(objects_by_input[p]) if p in objects_by_input else digest
                                      for p, digest in ledger.items()}))
    release.pack(project, work, project / 'uefi-zorn')
    sys.path.insert(0, str(project / 'UniXNU-upstream-630b85a307f1/scripts'))
    from unixnu import pipeline
    context = SimpleNamespace(work=work, name='zorn', config_name='zorn_ios26_defconfig', board={})
    files = pipeline.outputs(context)
    manifest = pipeline.write_manifest(context, {}, [patch], files)
    pipeline.verify(context, files, manifest)
    result = dict(boot_tag=tag, artifact=str(manifest), package_sha256=sha(manifest), source=str(staged),
                  input_manifest=str(bindings), link_receipt=str(receipt), kernel_sha256=sha(kernel),
                  compile_objects=len(dependencies), total_link_objects=len(ledger), device_ready=False)
    write(home / 'verified-offline.json', result)
    shutil.copyfile(__file__, home / 'replay.py')
    print(json.dumps(result))


if __name__ == '__main__':
    main()
