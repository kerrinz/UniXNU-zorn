#!/usr/bin/env python3
"""Compose a local root with the two colliding placeholders moved out of the scan directory."""

import argparse
from contextlib import contextmanager
import hashlib
import json
from pathlib import Path
import plistlib
import runpy
import subprocess

GPU = Path(__file__).resolve().parents[3] / 'gpu/ios26-screen-probe-foreground446'
MOUNTS = runpy.run_path(str(GPU / 'stage-root.py'))
PLACEHOLDERS = 'System/Library/AppPlaceholders'
ARCHIVE = 'redwood/stock-app-placeholders'
APPS = {'Calculator.app': 'com.apple.calculator', 'Weather.app': 'com.apple.weather'}


def pin(path):
    with path.open('rb') as stream:
        return dict(path=str(path), sha256=hashlib.file_digest(stream, 'sha256').hexdigest(),
                    bytes=path.stat().st_size)


def inspect(mount, alternate, actual_root='Applications'):
    apps = {}
    for name, identifier in APPS.items():
        actual = mount / actual_root / name
        stub = mount / alternate / name
        for directory in (actual, stub):
            if directory.resolve() != directory or not directory.is_dir():
                raise ValueError('Expected an ordinary stock bundle: ' + name)
        full, placeholder = (plistlib.loads((p/'Info.plist').read_bytes()) for p in (actual, stub))
        if any(info.get('CFBundleIdentifier') != identifier for info in (full, placeholder)):
            raise ValueError('Unexpected app identity: ' + name)
        exe = full['CFBundleExecutable']
        no_exe = placeholder.get('CFBundleExecutable')
        if Path(exe).name != exe or (no_exe and (Path(no_exe).name != no_exe or (stub/no_exe).exists())):
            raise ValueError('Expected a resource-only stock placeholder: ' + name)
        stat, app_stat = stub.stat(), actual.stat()
        apps[name] = dict(actual=pin(actual/exe)['sha256'],
                          placeholder=pin(stub/'Info.plist')['sha256'],
                          inode=stat.st_ino, mode=stat.st_mode, uid=stat.st_uid, gid=stat.st_gid,
                          original_owner=[app_stat.st_uid, app_stat.st_gid], original_inode=app_stat.st_ino)
    return apps


@contextmanager
def writable_clone(image, mount):
    mount.mkdir()
    attach = ['/usr/bin/hdiutil', 'attach', '-imagekey', 'diskimage-class=CRawDiskImage',
              '-readwrite', '-nobrowse', '-owners', 'off', '-mountpoint', mount, '-plist', image]
    rows = plistlib.loads(subprocess.check_output(attach, timeout=60))['system-entities']
    devices = {row['dev-entry'] for row in rows if 'dev-entry' in row}
    try:
        disk = plistlib.loads(subprocess.check_output(['/usr/sbin/diskutil', 'info', '-plist', mount], timeout=20))
        if (not any(row.get('mount-point') == str(mount) for row in rows)
                or disk.get('MountPoint') != str(mount) or disk.get('BusProtocol') != 'Disk Image'
                or disk.get('Writable') is not True):
            raise ValueError('Expected writable mount of the independent local clone')
        yield mount
    finally:
        subprocess.run(['/usr/bin/hdiutil', 'detach', min(devices, key=len)], check=True, timeout=30)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--persistent-root', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir()
    base = json.loads(args.persistent_root.read_text())
    root = Path(base['candidate']['path'])
    if pin(root) != base['candidate'] or root.stat().st_mode & 0o222:
        raise ValueError('Exact immutable persistent Data root required')
    paths = ('redwood/sbin/init', 'redwood/etc/var.skel', 'redwood/etc/rc',
             'usr/libexec/houji-system-apps', 'System/Library/LaunchDaemons/moe.houji.system-apps.plist')
    with MOUNTS['donor_image'](root, out/'source-ro') as mount:
        before = inspect(mount, PLACEHOLDERS)
        preserved = {name: pin(mount/name)['sha256'] for name in paths}
        if (mount/ARCHIVE).exists() or (mount/ARCHIVE).is_symlink():
            raise ValueError('Offline placeholder archive already exists')
    target = out/'ios26-root-placeholder-control.hfsx'
    subprocess.run(['/bin/cp', '-c', root, target], check=True)
    if root.samefile(target) or target.stat().st_size != root.stat().st_size:
        raise ValueError('Expected independent offline root clone')
    target.chmod(0o600)
    with writable_clone(target, out/'writable-clone') as writable_mount:
        archive = writable_mount / ARCHIVE
        if archive.resolve() != archive:
            raise ValueError('Unexpected symlink at the placeholder archive path')
        archive.mkdir(mode=0o755)
        for name in APPS:
            original = writable_mount / PLACEHOLDERS / name
            if original.resolve() != original:
                raise ValueError('Unexpected symlink in placeholder path')
            original.rename(archive / name)
    target.chmod(0o400)
    with MOUNTS['donor_image'](target, out/'candidate-ro') as mount:
        if (inspect(mount, ARCHIVE) != before
                or any((mount/PLACEHOLDERS/name).exists() or (mount/PLACEHOLDERS/name).is_symlink() for name in APPS)
                or any(pin(mount/name)['sha256'] != sha for name, sha in preserved.items())):
            raise ValueError('Placeholder relocation or protected root inputs differ')
        subprocess.run(['/usr/sbin/diskutil', 'verifyVolume', mount], check=True, timeout=120)
    if pin(root) != base['candidate']:
        raise ValueError('Source root changed')
    record = dict(passed=True, filesystem_verified=True, root_installed=False,
                  donor=base['donor'], previous=base['candidate'], candidate=pin(target),
                  filesystem_update='macOS native HFSX rename', apps_preserved=before, moved_out_of_scan=sorted(APPS),
                  preserved=preserved)
    (out/'compose-receipt.json').write_text(json.dumps(record, indent=2)+'\n')


if __name__ == '__main__':
    main()
