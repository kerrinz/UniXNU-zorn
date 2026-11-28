#!/usr/bin/env python3
"""Prepare one Bundle-directory or installer-state comparison on a local Data clone."""
import argparse
import json
from pathlib import Path
import plistlib
import runpy
import stat
import subprocess

HERE = Path(__file__).resolve().parent
BASE = runpy.run_path(str(HERE / 'prepare-migration-data-control.py'))
PIN = BASE['PIN']
MOUNT = BASE['CONTROL']['MOUNTS']['donor_image']
REL = Path('containers/Bundle')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--control', type=Path, required=True)
    parser.add_argument('--hfsplus', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--recheck-installer-migration', action='store_true',
                        help='derive from the Bundle-parent control and omit only MobileInstallation/MigrationInfo.plist')
    parser.add_argument('--hfs-source', type=Path)
    parser.add_argument('--bundle-installer-owner', action='store_true',
                        help='match the original container service global bundle owner, uid/gid 33')
    args = parser.parse_args()
    if args.bundle_installer_owner and not args.hfs_source:
        parser.error('--bundle-installer-owner requires --hfs-source')
    if args.bundle_installer_owner and args.recheck_installer_migration:
        parser.error('Select one isolated change')
    control = json.loads(args.control.read_text())
    source = Path(control['candidate']['path'])
    if source.resolve() != source or source.stat().st_mode & 0o222 or PIN(source) != control['candidate']:
        raise ValueError('Expected the immutable populated migration comparison')
    out = args.out.resolve()
    out.mkdir()
    target = out / 'migration-data.hfsx'
    subprocess.run(['/bin/cp', '-c', source, target], check=True)
    if target.samefile(source):
        raise ValueError('Expected an independent image')
    mi = Path('installd/Library/MobileInstallation')
    marker = mi/'MigrationInfo.plist'
    unchanged = {}
    removed = None
    with MOUNT(target, out/'before-ro', owners=True) as root:
        parent = (root/REL.parent).lstat()
        if not stat.S_ISDIR(parent.st_mode) or (parent.st_uid, parent.st_gid) != (0, 0):
            raise ValueError('Expected root-owned containers directory')
        if args.bundle_installer_owner:
            node = (root/REL).lstat()
            if (control.get('owner') != [0, 0] or (node.st_uid, node.st_gid) != (0, 0)
                    or not stat.S_ISDIR(node.st_mode) or stat.S_IMODE(node.st_mode) != 0o755
                    or any((root/REL).iterdir())):
                raise ValueError('Expected the empty root-owned Bundle control')
            commands = []
        elif args.recheck_installer_migration:
            if control.get('added_directory') != str(REL) or control.get('removed_installer_state'):
                raise ValueError('Expected the verified Bundle-parent comparison')
            for name in (marker, mi/'LastBuildInfo.plist', mi/'RoleUserMigration.plist'):
                path = root/name
                if path.resolve() != path or not path.is_file():
                    raise ValueError(f'Expected regular installer metadata at {name}')
                values = plistlib.loads(path.read_bytes())
                if values.get('ProductBuildVersion', values.get('MIHMigrationVersionNumber')) != '23G90':
                    raise ValueError(f'Installer metadata belongs to another build at {name}')
                if name == marker:
                    removed = dict(path=str(name), sha256=PIN(path)['sha256'])
                else:
                    unchanged[name] = PIN(path)['sha256']
            commands = [['rm', '/' + str(marker)]]
        else:
            if (root/REL).exists() or (root/REL).is_symlink():
                raise ValueError('Bundle already exists')
            commands = [['mkdir', '/containers/Bundle'], ['chmod', '755', '/containers/Bundle']]
    tool = args.hfsplus.resolve(strict=True)
    updater = None
    if args.bundle_installer_owner:
        verify = runpy.run_path(str(HERE/'compose-registrar.py'))
        verify['verify_source'](args.hfs_source, verify['HFS'], ['hfs', 'common', 'includes'])
        build = tool.parents[1]
        updater = out/'set-bundle-parent-owner'
        subprocess.run(['xcrun', 'clang', '-std=gnu17', '-Wall', '-Wextra', '-Werror', '-O2',
                        '-I', args.hfs_source/'includes', HERE/'SetBundleParentOwner.c',
                        build/'hfs/libhfs.a', build/'common/libcommon.a', '-lz', '-o', updater], check=True)
    target.chmod(0o600)
    try:
        if updater:
            subprocess.run([updater, target], check=True)
        for cmd in commands:
            subprocess.run([tool, target, *cmd], check=True)
    finally:
        target.chmod(0o400)
    owner = (33, 33) if args.bundle_installer_owner else (0, 0)
    with MOUNT(target, out/'after-ro', owners=True) as root:
        node = (root/REL).lstat()
        if ((node.st_uid, node.st_gid, node.st_mode) != (*owner, stat.S_IFDIR | 0o755)
                or any((root/REL).iterdir())):
            raise ValueError('Unexpected Bundle directory')
        if removed and ((root/marker).exists() or (root/marker).is_symlink() or
                        any(PIN(root/name)['sha256'] != digest for name, digest in unchanged.items())):
            raise ValueError('Installer metadata comparison differs from the intended change')
        for name, row in control['changes'].items():
            if PIN(root/name)['sha256'] != row['after']:
                raise ValueError('Migration preference changed')
        if PIN(root/BASE['SETUP'])['sha256'] != control['setup_sha256']:
            raise ValueError('Setup preference changed')
        subprocess.run(['/usr/sbin/diskutil', 'verifyVolume', root], check=True)
    if PIN(source) != control['candidate']:
        raise ValueError('Original comparison changed')
    result = dict(control, candidate=PIN(target), input_control=PIN(args.control.resolve()),
                  added_directory=str(REL), owner=list(owner), mode='0755', hfsplus=PIN(tool))
    if args.bundle_installer_owner:
        result['updater'] = PIN(updater)
        result['updater_source'] = PIN(HERE/'SetBundleParentOwner.c')
        result['bundle_owner_source'] = '23G90 com.apple.containermanagerd.system.plist --bundle-container-owner=_installd; passwd uid=33 gid=33'
    if removed:
        result['removed_installer_state'] = removed
    (out/'control.json').write_text(json.dumps(result, indent=2)+'\n')


if __name__ == '__main__':
    main()
