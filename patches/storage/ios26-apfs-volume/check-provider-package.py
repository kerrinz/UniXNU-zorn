#!/usr/bin/env python3
"""Check the APFS VFS registration object, release readers and packaged K80 kernel."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tomllib


def read(path):
    return json.loads(path.read_text())


def sha(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def undefined(path):
    return set(subprocess.check_output(['xcrun', 'nm', '-u', path], text=True).splitlines())


def verify(trial):
    link = read(trial / 'offline.json')
    package = read(trial / 'package-review.json')
    binding = link['retained_apfs']
    if package['kernel'] != link['kernel'] or package['retained_apfs'] != binding:
        raise ValueError('The package and native link select different inputs')
    config = trial / 'vfs_conf.o'
    recipe = read(trial / 'vfs_conf.o.command.json')
    original = Path(recipe['cwd']) / config.name
    old_symbols, symbols = undefined(original), undefined(config)
    apfs_symbols = {'_apfs_mountroot', '_apfs_vfsops', '_apfs_vnodeop_opv_desc'}
    if old_symbols - symbols != apfs_symbols or symbols - old_symbols:
        raise ValueError('The filesystem registration changes more than the built-in APFS references')
    command = read(trial / 'link.command.json')['arguments']
    members = Path(command[command.index('-filelist') + 1]).read_text().splitlines() + command
    objects = [Path(x) for x in members if x.endswith(('.o', '.cpo'))]
    owner, = [p for p in objects if p.name.endswith('-ZornUfsOwner26.cpo')]
    if objects.count(config) != 1 or original in objects or not any(
            'OSKext22loadKextWithIdentifier' in symbol for symbol in undefined(owner)):
        raise ValueError('The corrected registry or the board module-start call is absent')
    release = Path(binding['reader_release']['path'])
    if sha(release) != binding['reader_release']['sha256']:
        raise ValueError('The selected APFS native release changed')
    source = read(release)
    readers = ('apfs_lib.o', 'apfs_store.o', 'apfs_vfsops.o', 'apfs_vnops.o', 'apfs_write.o',
               'redwood_apfs_check.o', 'redwood_image.o')
    stage = {row['path']: row['sha256'] for row in link['staged_objects']}
    for name in readers:
        obj, = [p for p in objects if p.name == name]
        key = str(obj.relative_to(release.parent / 'native-build'))
        if sha(obj) != source['link_objects'][key] or sha(obj) != stage[str(obj)]:
            raise ValueError('Wrong APFS reader in final link: ' + name)
    kernel = Path(link['kernel']['path'])
    fat = Path(package['FAT']['path'])
    kernel_member = 'EFI/UniXNU/Payloads/kernel.macho'
    fat_kernel = subprocess.check_output(['mcopy', '-i', fat, '::/' + kernel_member, '-'])
    if (undefined(kernel) or sha(kernel) != link['kernel']['sha256']
            or hashlib.sha256(fat_kernel).hexdigest() != sha(kernel)
            or sha(fat) != package['FAT']['sha256']):
        raise ValueError('The FAT does not contain the exact fully linked kernel')
    menu = subprocess.check_output(['mcopy', '-i', fat, '::/EFI/UniXNU/unixnu.toml', '-'], text=True)
    entry, = tomllib.loads(menu)['entry']
    args = entry['args'].split()
    if (not {'zorn_wdt=1', 'zorn26_prearmed_recovery=1', 'zorn26_trial_seconds=300',
             'rootdev=md0', 'zorn26_data_write=1'} <= set(args)
            or any(arg.partition('=')[0] == 'launchd_unsecure_cache' for arg in args)
            or not package['apfs_root_cache'] or package['device_runs'] or package['device_ready']):
        raise ValueError('Unexpected cache, recovery or qualification state')
    for role in ('boot', 'FD', 'BootShim', 'ADT', 'menu', 'firmware'):
        if sha(Path(package[role]['path'])) != package[role]['sha256']:
            raise ValueError('Archived package member changed: ' + role)
    return dict(boot_tag=link['boot_tag'], kernel_sha256=sha(kernel), boot_sha256=package['boot']['sha256'],
                linked_objects=len(objects), kernel_bytes=kernel.stat().st_size, undefined_symbols=0,
                removed_registry_references=sorted(apfs_symbols), reader_objects=list(readers),
                menu_bytes=len(entry['args'].encode('ascii')), APFS_device_runs=package['device_runs'])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('trial', type=Path)
    print(json.dumps(verify(parser.parse_args().trial.resolve(strict=True)), indent=2))
