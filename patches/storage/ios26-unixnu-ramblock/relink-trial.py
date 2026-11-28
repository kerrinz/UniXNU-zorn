#!/usr/bin/env python3
"""Relink the official RamBlock K80 trial with a fresh identity and CDC counters."""
import argparse
import json
from pathlib import Path
import re
import runpy
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
BUILD = runpy.run_path(str(HERE / 'link-startup.py'))
RELEASE = runpy.run_path(str(BUILD['REPO'] / 'scripts/build-ios26-release.py'))
IDENTITIES = ('ZornPlatformRecordIdentity26.h', 'ZornPlatformTrialIdentity26.h')


def checked_recipe(obj):
    return BUILD['read_json'](obj.with_suffix('.command.json'))


def replace(text, old, new, count):
    if text.count(old) != count:
        raise ValueError(f'Expected {count} occurrences of {old!r}')
    return text.replace(old, new)


def identity_wire(value):
    return ','.join(f'0x{value[i:i+2]}' for i in range(0, len(value), 2))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--baseline', type=Path, required=True)
    parser.add_argument('--startup', type=Path)
    parser.add_argument('--official-build', type=Path)
    parser.add_argument('--handoff-only', action='store_true',
                        help='retain the baseline kernel composition and rotate its identity')
    parser.add_argument('--embedded-seed-evidence', type=Path,
                        help='embed the exact seed described by the read-only startup receipt')
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--boot-tag', required=True)
    args = parser.parse_args()
    baseline = args.baseline.resolve(strict=True)
    if args.handoff_only:
        if args.startup or args.official_build or args.embedded_seed_evidence:
            parser.error('--handoff-only uses no RamBlock build inputs')
    elif not (args.startup and args.official_build):
        parser.error('RamBlock mode requires --startup and --official-build')
    output = args.output.resolve()
    old_tag = BUILD['read_json'](baseline / 'inputs.json')['boot_tag']
    tag = args.boot_tag
    if not re.fullmatch('[0-9a-f]{32}', tag) or tag[:12] == old_tag[:12]:
        raise ValueError('Expected a fresh 128-bit boot tag and USB identity')

    output.mkdir(parents=True)
    source = output / 'source'
    deferred = False
    if args.handoff_only:
        source.mkdir()
        shutil.copyfile(baseline / 'source/ZornUfsOwner26.cpp', source / 'ZornUfsOwner26.cpp')
        link = BUILD['read_json'](baseline / 'link-command.json')
    else:
        startup = args.startup.resolve(strict=True)
        shutil.copytree(startup / 'source', source)
        deferred = BUILD['read_json'](startup / 'verified-offline.json').get('deferred_personalities', False)
        link = BUILD['read_json'](startup / 'link.command.json')['arguments']
    identity_dir = source / 'record-identity'
    identity_dir.mkdir()
    for name in IDENTITIES:
        text = (baseline / 'source/record-identity' / name).read_text()
        (identity_dir / name).write_text(replace(text, identity_wire(old_tag), identity_wire(tag), 1))
    owner = source / 'ZornUfsOwner26.cpp'
    owner.write_text(replace(owner.read_text(), old_tag, tag, 2))
    cdc = source / 'ZornUsbCdc26.c'
    old_cdc = (baseline / 'source' / cdc.name).read_text()
    cdc.write_text(replace(old_cdc, old_tag[:12].upper(), tag[:12].upper(), 1))
    if not args.handoff_only and not deferred:
        for name in ('trial-observation.patch', 'trial-owner-observation.patch'):
            subprocess.run(['patch', '--batch', '--fuzz=0', '-p1', '-i', HERE / name],
                           cwd=source, check=True)
    embedded_seed = None
    if args.embedded_seed_evidence:
        embedded_seed = BUILD['read_json'](args.embedded_seed_evidence)['data_seed']
        seed = Path(embedded_seed['path']).resolve(strict=True)
        if BUILD['file_pin'](seed)['sha256'] != embedded_seed['sha256']:
            raise ValueError('The retained Data seed differs from its receipt')
        seed_bytes = seed.read_bytes()
        if not seed_bytes.startswith(b'DBRDISK1') or not 32 < len(seed_bytes) < 2 << 20:
            raise ValueError('Expected the existing packed seed under 2 MiB')
        with (source / 'ramblock/ZornRetainedPackedSeed26.inc').open('w') as stream:
            stream.write('static constexpr char zornRetainedPackedSeed[] =\n')
            for offset in range(0, len(seed_bytes), 32):
                row = seed_bytes[offset:offset + 32]
                stream.write('    "' + ''.join(f'\\x{value:02x}' for value in row) + '"\n')
            stream.write('    ;\n')
        subprocess.run(['patch', '--batch', '--fuzz=0', '-p1', '-i', HERE / 'embedded-seed.patch'],
                       cwd=source, check=True)
    list_index = link.index('-filelist') + 1
    listed = Path(link[list_index]).read_text().splitlines()
    objects = [Path(item) for item in dict.fromkeys(listed + link) if item.endswith(('.cpo', '.o'))]
    selected = {}
    baseline_recipes = baseline / 'objects'
    for obj in objects:
        previous = baseline_recipes / obj.name
        dependencies = previous.with_suffix('.d')
        if not dependencies.is_file():
            continue
        uses_identity = any(name in dependencies.read_text() for name in IDENTITIES)
        if uses_identity or obj.name.endswith('-ZornUsbCdc26.o'):
            selected[obj] = BUILD['read_json'](Path(str(previous) + '.command.json'))
    changed = {owner.name: owner, cdc.name: cdc}
    if not args.handoff_only:
        official = args.official_build.resolve(strict=True)
        core, = (obj for obj in selected if obj.name.endswith('-ZornUfsCore26.cpo'))
        selected[core] = BUILD['read_json'](official / (core.stem + '.compile.json'))
        ram, = (obj for obj in objects if obj.name == 'NativeRamBlock.cpo')
        selected[ram] = checked_recipe(ram)
        changed['NativeRamBlock.cpp'] = source / 'ramblock/NativeRamBlock.cpp'
    replacements = {}
    for obj, recipe in selected.items():
        cmd = recipe['arguments'].copy()
        for i, arg in enumerate(cmd):
            filename = Path(arg).name
            if filename in changed and Path(arg).is_file():
                cmd[i] = str(changed[filename])
            if i == 0 or cmd[i - 1] != '-ivfsoverlay':
                continue
            overlay = BUILD['read_json'](Path(arg))
            for node in overlay['roots']:
                target = Path(node.get('external-contents', ''))
                if target.name in IDENTITIES:
                    node['external-contents'] = str(identity_dir / target.name)
                elif target.name in changed:
                    node['external-contents'] = str(changed[target.name])
            updated = output / (obj.name + '.' + str(i) + '.vfs.json')
            BUILD['write_json'](updated, overlay)
            cmd[i] = str(updated)
        # Direct quote includes from sources in the baseline also use this overlay.
        aliases = [dict(type='file', name=str(baseline / 'source/record-identity' / name),
                        **{'external-contents': str(identity_dir / name)}) for name in IDENTITIES]
        aliases += [dict(type='file', name=str(identity_dir / name),
                         **{'external-contents': str(identity_dir / name)}) for name in IDENTITIES]
        override = output / 'identity.vfs.json'
        BUILD['write_json'](override, {'version': 0, 'use-external-names': False, 'roots': aliases})
        cmd.extend(['-ivfsoverlay', str(override), '-iquote', str(identity_dir)])
        new_obj = output / obj.name
        RELEASE['new_output_paths'](cmd, new_obj)
        cwd = recipe['cwd']
        BUILD['write_json'](Path(str(new_obj) + '.command.json'), dict(arguments=cmd, cwd=cwd))
        RELEASE['checked'](cmd, cwd=cwd, log=new_obj.with_suffix('.log'))
        content = new_obj.read_bytes()
        if obj.name != 'NativeRamBlock.cpo' and not obj.name.endswith('-ZornUsbCdc26.o'):
            identity = new_obj.with_suffix('.d').read_text()
            if (not any(name in identity for name in IDENTITIES)
                    or bytes.fromhex(tag) not in content or bytes.fromhex(old_tag) in content):
                raise ValueError(f'Recompiled native record identity differs for {new_obj}')
        if obj.name.endswith('-ZornUsbCdc26.o'):
            if ('ZORN26' + tag[:12].upper()).encode() not in content:
                raise ValueError(f'Recompiled USB identity differs for {new_obj}')
        replacements[str(obj)] = str(new_obj)

    filelist = output / 'link.filelist'
    filelist.write_text(''.join(replacements.get(path, path) + '\n' for path in listed))
    link = [replacements.get(item, item) for item in link]
    link[list_index] = str(filelist)
    kernel = output / 'kernel.macho'
    link[link.index('-o') + 1] = str(kernel)
    BUILD['write_json'](output / 'link.command.json', dict(arguments=link, cwd=str(output)))
    RELEASE['checked'](link, cwd=output, log=output / 'link.log')
    with kernel.open('rb') as stream:
        if stream.read(16).hex() != 'cffaedfe0c000001020000c002000000':
            raise ValueError('Wrong arm64e kernel header')
    if subprocess.check_output(['xcrun', 'nm', '-u', kernel]).strip():
        raise ValueError('Unresolved kernel symbols')
    if embedded_seed and kernel.read_bytes().count(seed_bytes) != 1:
        raise ValueError('Expected exactly one linked copy of the embedded seed')
    pin = BUILD['file_pin']
    BUILD['write_json'](output / 'link-receipt.json', dict(
        boot_tag=tag, previous_boot_tag=old_tag, kernel=pin(kernel), handoff_only=args.handoff_only,
        embedded_seed=embedded_seed, deferred_personalities=deferred,
        identity={name: pin(identity_dir / name) for name in IDENTITIES},
        recompiled=[pin(Path(path)) for path in replacements.values()],
        link=pin(output / 'link.command.json'), filelist=pin(filelist), device_runs=0))
    print(kernel)


if __name__ == '__main__':
    main()
