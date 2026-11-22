#!/usr/bin/env python3
"""Build the v385 K80 partial scanout copy against the pinned v384 native release."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import runpy
import shutil
import struct
import subprocess
import sys
from types import SimpleNamespace
from uuid import uuid4


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
BASELINE = REPO / 'docs/evidence/k80-gpu-v384-present-wake-offline-2026-11-20.json'
IDENTITIES = ('ZornPlatformRecordIdentity26.h', 'ZornPlatformTrialIdentity26.h')
CHANGES = ('ZornGopLiveSession348.h', 'MiniIOMobileFramebuffer.cpp',
           'ZornUsbCdc26.c', 'ZornUfsOwner26.cpp', *(f'record-identity/{name}' for name in IDENTITIES))
EXPECTED = {'houji_recovery26', 'MiniIOMobileFramebuffer', 'ZornUfsOwner26', 'ZornHfsRoot26',
            'ZornUfsCore26', 'ZornPlatformRecordStart26', 'ZornUsbCdc26', 'ZornUiSceneService269'}


def wire(tag):
    return ','.join('0x' + tag[index:index + 2] for index in range(0, 32, 2))


def replace(path, old, new, count):
    data = path.read_text()
    if data.count(old) != count:
        raise ValueError(f'Archived identity differs in {path}')
    path.write_text(data.replace(old, new))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('project', type=Path)
    options = parser.parse_args()
    project = options.project.resolve()
    assert project / 'UniXNU-zorn' == REPO
    release = SimpleNamespace(**runpy.run_path(str(REPO / 'scripts/build-ios26-release.py')))
    read, save, sha, require_hash = release.read_json, release.write_json, release.sha256, release.require_hash
    evidence = read(BASELINE)

    def checked_input(role):
        pin = evidence[role]
        return require_hash(Path(pin['path']), pin['sha256'])

    parent_manifest = checked_input('package_manifest')
    parent_receipt = checked_input('link_receipt')
    parent_verify = checked_input('verify_result')
    parent_link = checked_input('link_command')
    prior_binding = read(checked_input('source_binding'))
    native = read(parent_receipt)
    verified = read(parent_verify)
    oldtag = evidence['boot_tag']
    assert oldtag == verified['boot_tag'] == prior_binding['boot_tag'] and prior_binding['live_te'] == 1
    assert verified['package_sha256'] == sha(parent_manifest) and native['cpu_page_bytes'] == 16384
    assert native['kernel_sha256'] == verified['kernel_sha256'] == sha(checked_input('kernel'))
    source = Path(verified['source'])
    ledger = {Path(path): digest for path, digest in native['link_objects'].items()}
    assert native['objects'] == len(ledger) == 1400 and native['undefined_symbols'] == 0

    tag = uuid4().hex
    home = parent_verify.parent.parent / f'k80-gpu-v385-partial-seed-one-te-{tag}'
    work = home / 'release/ios-26.6.2-23G90/zorn_ios26'
    staged = home / 'source'
    objects = home / 'objects'
    objects.mkdir(parents=True)
    work.mkdir(parents=True)
    print(home, flush=True)
    subprocess.run(['/bin/cp', '-cR', source, staged], check=True)
    patch = HERE / 'candidate.patch'
    subprocess.run(['git', 'apply', '--whitespace=error', patch], cwd=staged, check=True)
    for name in IDENTITIES:
        replace(staged / 'record-identity' / name, wire(oldtag), wire(tag), 1)
    replace(staged / 'ZornUsbCdc26.c', oldtag[:12].upper(), tag[:12].upper(), 1)
    replace(staged / 'ZornUfsOwner26.cpp', oldtag, tag, 2)
    for name in CHANGES:
        before = prior_binding['changed_sources'].get(name)
        if before:
            require_hash(source / name, before['after'])

    dependencies = {}
    changed_names = {Path(name).name for name in CHANGES}
    for path, digest in ledger.items():
        require_hash(path, digest)
        dep = path.with_suffix('.d')
        if dep.is_file():
            names = {Path(word).name for word in dep.read_text().split()} & changed_names
            if names:
                dependencies[path] = names
    assert {path.stem.split('-', 1)[1] for path in dependencies} == EXPECTED
    assert len(dependencies) == len(EXPECTED)

    def relocate(text):
        return text.replace(str(source), str(staged))

    def compile_object(path):
        original = path.with_name(path.name + '.command.json')
        recipe = read(original)
        args = [relocate(arg) for arg in recipe['arguments']]
        target = objects / path.name
        release.new_output_paths(args, target)
        identity_aliases = {}
        for index, flag in enumerate(args[:-1]):
            if flag == '-ivfsoverlay':
                previous = Path(args[index + 1])
                next_overlay = objects / f'{path.name}.{index}.vfs.json'
                next_overlay.write_text(relocate(previous.read_text()))
                args[index + 1] = str(next_overlay)
                identity_aliases.update({entry['name']: entry['external-contents']
                                         for entry in read(next_overlay)['roots']
                                         if entry['type'] == 'file' and Path(entry['name']).name in IDENTITIES})
        if path.stem.endswith('-ZornUiSceneService269'):
            assert '-DZORN_SCANOUT_TEST_TE=1' in args
        cwd = relocate(recipe['cwd'])
        command = target.with_name(target.name + '.command.json')
        save(command, dict(arguments=args, cwd=cwd, prior_recipe=str(original),
                           prior_recipe_sha256=sha(original)))
        release.checked(args, cwd=cwd, log=target.with_suffix('.log'))
        resolved = {Path(word) for word in target.with_suffix('.d').read_text().split()}
        for name in dependencies[path] - set(IDENTITIES):
            assert staged / name in resolved, (name, path)
        for name in dependencies[path] & set(IDENTITIES):
            aliases = {identity_aliases.get(str(dep)) for dep in resolved if dep.name == name}
            assert aliases == {str(staged / 'record-identity' / name)}, (name, aliases)
        return target

    with ThreadPoolExecutor(max_workers=4) as pool:
        rebuilt = dict(zip(dependencies, pool.map(compile_object, dependencies), strict=True))
    source_pin = home / 'inputs.json'
    scene, = [target for target in rebuilt.values() if target.stem.endswith('-ZornUiSceneService269')]
    save(source_pin, dict(boot_tag=tag, previous_boot_tag=oldtag, live_te=1, device_ready=False,
                          live_te_compile_recipe=str(scene) + '.command.json',
                          parent_release_sha256=sha(parent_manifest), parent_native_receipt_sha256=sha(parent_receipt),
                          candidate_patch_sha256=sha(patch),
                          changed_sources={name: dict(before=sha(source / name), after=sha(staged / name))
                                           for name in CHANGES},
                          recompiled={str(target): sha(target) for target in rebuilt.values()},
                          affected_dependencies={str(path): sorted(names) for path, names in dependencies.items()}))
    kernel = work / 'kernel/kernel.macho'
    kernel.parent.mkdir()
    args = read(parent_link)
    list_arg = args.index('-filelist') + 1
    original_list = [Path(line) for line in Path(args[list_arg]).read_text().splitlines()]
    direct = [Path(arg) for arg in args if Path(arg) in ledger]
    assert len(original_list) + len(direct) == len(ledger) and set(original_list + direct) == ledger.keys()
    filelist = home / 'link.filelist'
    filelist.write_text(''.join(f'{rebuilt.get(path, path)}\n' for path in original_list))
    args = [str(rebuilt.get(Path(arg), arg)) for arg in args]
    args[list_arg] = str(filelist)
    args[args.index('-o') + 1] = str(kernel)
    save(home / 'link-command.json', args)
    release.checked(args, cwd=home, log=home / 'link.log')
    with kernel.open('rb') as stream:
        assert struct.unpack('<IIII', stream.read(16)) == (0xfeedfacf, 0x100000c, 0xc0000002, 2)
    assert not subprocess.check_output(['xcrun', 'nm', '-u', kernel]).strip()
    kernel_pin = work / 'kernel/native-inputs.json'
    save(kernel_pin, dict(kernel_sha256=sha(kernel), compile_level='incremental', cpu_page_bytes=16384,
                          profile='ios-26.6.2-23G90', objects=len(ledger), undefined_symbols=0,
                          recompiled=len(rebuilt), retained=len(ledger) - len(rebuilt), device_ready=False,
                          inputs_sha256=sha(source_pin),
                          link_objects={str(rebuilt.get(path, path)): sha(rebuilt[path]) if path in rebuilt else digest
                                        for path, digest in ledger.items()}))
    release.pack(project, work, project / 'uefi-zorn')
    sys.path.insert(0, str(project / 'UniXNU-upstream-630b85a307f1/scripts'))
    from unixnu import pipeline
    context = SimpleNamespace(work=work, name='zorn', config_name='zorn_ios26_defconfig', board={})
    files = pipeline.outputs(context)
    manifest = pipeline.write_manifest(context, {}, [patch], files)
    pipeline.verify(context, files, manifest)
    result = dict(boot_tag=tag, artifact=str(manifest), package_sha256=sha(manifest), source=str(staged),
                  input_manifest=str(source_pin), link_receipt=str(kernel_pin), kernel_sha256=sha(kernel),
                  compile_objects=len(rebuilt), total_link_objects=len(ledger), device_ready=False)
    save(home / 'verified-offline.json', result)
    shutil.copyfile(__file__, home / 'replay.py')
    print(json.dumps(result))


if __name__ == '__main__':
    main()
