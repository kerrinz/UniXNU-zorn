#!/usr/bin/env python3
"""Build the K80 indexed IB diagnostics with the exact v408 native inputs."""

import argparse
import hashlib
from pathlib import Path
import runpy
import subprocess
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
BASE = REPO/'docs/evidence/k80-gpu-v408-staging-cdc-offline-2026-11-20.json'
ORIGINAL_SHA256 = '248bf4d653d57c9b98bf78336b853a0421bb4eaf6eea697127784058afc76634'



def finish(project, home):
    """Continue after the verified native link when an existing FAT is complete."""
    release = SimpleNamespace(**runpy.run_path(str(REPO/'scripts/build-ios26-release.py')))
    inputs = home/'inputs.json'
    binding = release.read_json(inputs)
    assert binding['baseline_version'] == 408 and not binding['device_ready']
    assert home.name == 'k80-gpu-v410-ib-mapping-lookup-' + binding['boot_tag']
    work = home/'release/ios-26.6.2-23G90/zorn_ios26'
    kernel = work/'kernel/kernel.macho'
    receipt = work/'kernel/native-inputs.json'
    native = release.read_json(receipt)
    patch = release.require_hash(HERE/'kernel.patch', binding['candidate_patch_sha256'])
    assert native['inputs_sha256'] == release.sha256(inputs)
    release.require_hash(kernel, native['kernel_sha256'])
    assert native['cpu_page_bytes'] == 16384 and native['objects'] == 1400 and native['undefined_symbols'] == 0
    for name, digest in native['link_objects'].items():
        release.require_hash(Path(name), digest)
    for path, change in binding['changed_sources'].items():
        release.require_hash(home/'source'/path, change['after'])
    release.pack(project, work, project/'uefi-zorn', reuse_payload=True)
    sys.path.insert(0, str(project/'UniXNU-upstream-630b85a307f1/scripts'))
    from unixnu import pipeline
    context = SimpleNamespace(work=work, name='zorn', config_name='zorn_ios26_defconfig', board={})
    files = pipeline.outputs(context)
    manifest = pipeline.write_manifest(context, {}, [patch], files)
    pipeline.verify(context, files, manifest)
    release.write_json(home/'verified-offline.json', dict(
        boot_tag=binding['boot_tag'], artifact=str(manifest), package_sha256=release.sha256(manifest),
        source=str(home/'source'), input_manifest=str(inputs), link_receipt=str(receipt),
        kernel_sha256=native['kernel_sha256'], compile_objects=native['recompiled'],
        total_link_objects=native['objects'], device_ready=False))

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('project', type=Path)
    parser.add_argument('--finish', type=Path, help='resume packaging from a complete FAT after a native link')
    args = parser.parse_args()
    if args.finish:
        finish(args.project.resolve(), args.finish.resolve())
        return
    original = HERE.with_name('ios26-flat-prefix389')/'replay.py'
    data = original.read_bytes()
    if hashlib.sha256(data).hexdigest() != ORIGINAL_SHA256:
        raise ValueError('The retained native recipe differs')
    edits = {
        'HERE = Path(__file__).resolve().parent': f'HERE = Path({str(original.parent)!r})',
        'EXPECTED_OBJECTS = {DISPLAY,': '''VM = 'direct-runtime/ZornGen7DirectVm26'
SUBMIT = 'direct-runtime/ZornGen7DirectSubmit26.cpp'
VM_USERS = {'ZornGen7SmmuDomain26', 'ZornGen7HostGpuTables26', 'ZornGen7DirectVm26', 'ZornGen7DirectSubmit26',
            'ZornGen7DirectClient26', 'ZornGen7ProcessTables26', 'ZornGen7HostRing26'}
EXPECTED_OBJECTS = {*VM_USERS, 'ZornUiSceneService269',''',
        r'''    if len(patch_stats) != 1 or patch_stats[0].split('\t')[-1] != f'{DISPLAY}.cpp':
        raise ValueError('Expected a patch limited to MiniIOMobileFramebuffer.cpp')''':
            r'''    if {line.split('\t')[-1] for line in patch_stats} != {VM + '.h', VM + '.cpp', SUBMIT}:
        raise ValueError('Expected changes in the VM and its submit caller')''',
        '''    changed = {f'{DISPLAY}.cpp', 'ZornUsbCdc26.c', 'ZornUfsOwner26.cpp',
               *(f'record-identity/{name}' for name in identities)}
    for name in sorted(changed):
        exact(source / name, before['changed_sources'][name]['after'])''':
            '''    changed = {VM + '.h', VM + '.cpp', SUBMIT, 'ZornUsbCdc26.c', 'ZornUfsOwner26.cpp',
               *(f'record-identity/{name}' for name in identities)}
    for name in sorted(changed - {VM + '.h', VM + '.cpp', SUBMIT}):
        exact(source / name, before['changed_sources'][name]['after'])''',
        '''    def relocate(text):
        return text.replace(str(source), str(staged))''':
            '''    compiled_vm, = [path for path in dependencies if path.stem.endswith('-ZornGen7DirectVm26')]
    previous_vm, = [Path(dep) for dep in compiled_vm.with_suffix('.d').read_text().split() if dep.endswith(VM + '.cpp')]
    previous_root = previous_vm.parents[1]
    for suffix in ('.h', '.cpp'):
        exact(source / (VM + suffix), sha(previous_root / (VM + suffix)))
    compiled_submit, = [path for path in dependencies if path.stem.endswith('-ZornGen7DirectSubmit26')]
    previous_submit, = [Path(dep) for dep in compiled_submit.with_suffix('.d').read_text().split()
                        if dep.endswith(SUBMIT)]
    exact(source / SUBMIT, sha(previous_submit))
    client, = [path for path in dependencies if path.stem.endswith('-ZornGen7DirectClient26')]
    index_name = 'NativeAdrenoHandleIndex.h'
    index_path, = [Path(dep) for dep in client.with_suffix('.d').read_text().split() if dep.endswith('/' + index_name)]
    assert 'template<size_t Slots> class NativeAdrenoHandleIndex' in index_path.read_text()
    inherited = (previous_vm, previous_root / (VM + '.h'), previous_submit, index_path)
    write(home/'prior-vm-inputs.json', {str(p): sha(p) for p in inherited})

    def relocate(text):
        return (text.replace(str(source), str(staged))
                    .replace(str(previous_vm), str(staged / (VM + '.cpp')))
                    .replace(str(previous_submit), str(staged / SUBMIT)))''',
        '''        aliases = {}
        for index, flag in enumerate(args[:-1]):''':
            '''        aliases = {}
        if path.stem.split('-', 1)[1] in VM_USERS:
            vm_header = str(staged / (VM + '.h'))
            # A VFS file may be opened through a historical virtual path.
            # Redirect known virtual names and direct parent-source includes.
            for dep in path.with_suffix('.d').read_text().split():
                if dep.endswith('/' + Path(VM).name + '.h'):
                    aliases[relocate(dep)] = vm_header
        for index, flag in enumerate(args[:-1]):''',
        '''                overlay.write_text(relocate(Path(args[index + 1]).read_text()))
                args[index + 1] = str(overlay)
                aliases.update({row['name']: row['external-contents'] for row in read(overlay)['roots']
                                if row['type'] == 'file' and Path(row['name']).name in identities})''':
            '''                contents = json.loads(relocate(Path(args[index + 1]).read_text()))
                for row in contents['roots']:
                    if row['type'] != 'file':
                        continue
                    name = Path(row['name']).name
                    if path.stem.split('-', 1)[1] in VM_USERS and name == Path(VM).name + '.h':
                        aliases[row['name']] = vm_header
                        row['external-contents'] = vm_header
                    if name in identities:
                        aliases[row['name']] = row['external-contents']
                write(overlay, contents)
                args[index + 1] = str(overlay)
        if path.stem.split('-', 1)[1] in VM_USERS:
            overlay = objects / f'{path.name}.vm-abi.vfs.json'
            files = [dict(type='file', name=name, **{'external-contents': value})
                     for name, value in aliases.items() if value == vm_header and name != value]
            write(overlay, {'version': 0, 'use-external-names': False, 'roots': files})
            args.extend(['-ivfsoverlay', str(overlay)])''',
        '''        for name in dependencies[path] - identities:
            assert staged / name in resolved, (name, path)
        for name in dependencies[path] & identities:
            assert {aliases.get(str(dep)) for dep in resolved if dep.name == name} == {
                str(staged / 'record-identity' / name)}''':
            '''        for name in dependencies[path]:
            relative = next((n for n in changed if Path(n).name == name), None)
            assert relative is not None
            actual = {aliases.get(str(dep), str(dep)) for dep in resolved if dep.name == name}
            assert actual == {str(staged / relative)}, (name, path, actual)
        if path.stem.split('-', 1)[1] in VM_USERS:
            assert index_path in resolved, (path, index_path)''',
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
    assert command.count("pinned('verify_result')") == 2
    command = command.replace("pinned('verify_result')", "pinned('verified_offline')")
    assert command.count("baseline_version=baseline['version']") == 1
    command = command.replace("baseline_version=baseline['version']", "baseline_version=408")
    for old, new in edits.items():
        if command.count(old) != 1:
            raise ValueError('The native recipe edit points differ')
        command = command.replace(old, new)
    with TemporaryDirectory(prefix='zorn-ib-mapping-lookup-') as scratch:
        script = Path(scratch)/'replay.py'
        script.write_text(command)
        subprocess.run([sys.executable, '-B', str(script), str(args.project.resolve()), '--label',
                        'v410-ib-mapping-lookup', '--baseline', str(BASE), '--patch', str(HERE/'kernel.patch')], check=True)


if __name__ == '__main__':
    main()
