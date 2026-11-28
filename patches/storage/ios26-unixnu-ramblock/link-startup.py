#!/usr/bin/env python3
"""Link the K80 read-only RamBlock startup candidate from archived inputs."""
import argparse
import hashlib
import json
from pathlib import Path
import runpy
import shutil
import subprocess

PATCHES = Path(__file__).resolve().parent
REPO = PATCHES.parents[2]


def read_json(path):
    return json.loads(path.read_text())


def file_pin(path):
    with path.open('rb') as stream:
        return dict(path=str(path), sha256=hashlib.file_digest(stream, 'sha256').hexdigest())


def write_json(path, record):
    path.write_text(json.dumps(record, indent=2) + '\n')


def compile_source(origin, source, recipe, destination):
    release = runpy.run_path(str(REPO / 'scripts/build-ios26-release.py'))
    arguments = recipe['arguments'].copy()
    position, = (i for i, arg in enumerate(arguments) if arg == str(origin))
    arguments[position] = str(source)
    release['new_output_paths'](arguments, destination)
    cwd = recipe.get('cwd') or recipe['directory']
    write_json(destination.with_suffix('.command.json'), dict(arguments=arguments, cwd=cwd))
    release['checked'](arguments, cwd=cwd, log=destination.with_suffix('.log'))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--ramblock', required=True, type=Path, help='clean pinned UniXNU/RamBlock checkout')
    parser.add_argument('--official-build', required=True, type=Path, help='archived compile-and-link directory')
    parser.add_argument('--deferred-personalities', action='store_true',
                        help='install the RamBlock personalities after the native CDC checkpoint')
    parser.add_argument('--output', required=True, type=Path, help='new directory')
    args = parser.parse_args()
    ramblock = args.ramblock.resolve(strict=True)
    revision = subprocess.check_output(['git', '-C', ramblock, 'rev-parse', 'HEAD'], text=True).strip()
    if (revision != '25c57e0e9b68bf452dd1986914525edc9d2320bc'
            or subprocess.check_output(['git', '-C', ramblock, 'status', '--porcelain'])):
        raise ValueError('expected the clean official RamBlock source')
    official_build = args.official_build.resolve(strict=True)
    output = args.output.resolve()
    output.mkdir(parents=True)
    link = read_json(official_build / 'official-link.json')
    filelist_index = link.index('-filelist') + 1
    filelist = Path(link[filelist_index]).read_text().splitlines()
    all_objects = [Path(path) for path in dict.fromkeys(filelist + link)]
    config, = (obj for obj in all_objects if obj.name == 'KernelConfigTables.cpo')
    owner, = (obj for obj in all_objects if obj.name.endswith('-ZornUfsOwner26.cpo'))
    ram, = (obj for obj in all_objects if obj.name == 'NativeRamBlock.cpo')
    config_recipe, _ = json.JSONDecoder().raw_decode(Path(str(config) + '.json').read_text())
    owner_recipe = read_json(Path(str(owner) + '.command.json'))
    ram_recipe = read_json(official_build / 'NativeRamBlock.compile.json')
    ram_origin, = (Path(arg) for arg in ram_recipe['arguments'] if arg.endswith('/NativeRamBlock.cpp'))
    owner_origin, = (Path(arg) for arg in owner_recipe['arguments'] if arg.endswith('/ZornUfsOwner26.cpp'))

    source = output / 'source'
    (source / 'iokit').mkdir(parents=True)
    ram_source = source / 'ramblock'
    shutil.copytree(ramblock, ram_source, ignore=shutil.ignore_patterns('.git'))
    config_origin = Path(config_recipe['file'])
    shutil.copyfile(config_origin, source / 'iokit' / config_origin.name)
    shutil.copyfile(owner_origin, source / owner_origin.name)
    suffix = '-deferred' if args.deferred_personalities else ''
    patches = {
        f'kernel-config{suffix}.patch': source,
        f'ufs-owner{suffix}.patch': source,
        'ramblock.patch': ram_source,
    }
    for name, directory in patches.items():
        subprocess.run(['patch', '--batch', '--fuzz=0', '-p1', '-i', PATCHES / name],
                       cwd=directory, check=True)
    if args.deferred_personalities:
        name = 'trial-observation.patch'
        subprocess.run(['patch', '--batch', '--fuzz=0', '-p1', '-i', PATCHES / name],
                       cwd=source, check=True)
        patches[name] = source

    replacements = {}
    for old, origin, replacement, recipe in (
        (config, config_origin, source / 'iokit' / config_origin.name, config_recipe),
        (owner, owner_origin, source / owner_origin.name, owner_recipe),
        (ram, ram_origin, ram_source / ram_origin.name, ram_recipe),
    ):
        target = output / old.name
        compile_source(origin, replacement, recipe, target)
        replacements[str(old)] = str(target)

    objects = output / 'link.filelist'
    objects.write_text(''.join(replacements.get(path, path) + '\n' for path in filelist))
    link = [replacements.get(arg, arg) for arg in link]
    link[filelist_index] = str(objects)
    kernel = output / 'kernel-ramblock-startup.macho'
    link[link.index('-o') + 1] = str(kernel)
    write_json(output / 'link.command.json', dict(arguments=link, cwd=str(output)))
    with (output / 'link.log').open('w') as log:
        subprocess.run(link, cwd=output, stdout=log, stderr=subprocess.STDOUT, check=True)
    if subprocess.check_output(['xcrun', 'nm', '-u', kernel]).strip():
        raise ValueError('linked kernel has unresolved symbols')
    write_json(output / 'verified-offline.json', dict(
        kernel=file_pin(kernel), ramblock_revision=revision,
        patches=[file_pin(PATCHES / name) for name in patches],
        replaced_objects=[file_pin(Path(path)) for path in replacements.values()],
        link=file_pin(output / 'link.command.json'), filelist=file_pin(objects),
        deferred_personalities=args.deferred_personalities, boot_ready=False, device_runs=0))
    print(kernel)


if __name__ == '__main__':
    main()
