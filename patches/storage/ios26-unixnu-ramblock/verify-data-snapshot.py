#!/usr/bin/env python3
"""Verify the iOS 26 PID 1 template marker on a local Recovery snapshot."""

import argparse
from contextlib import contextmanager
import hashlib
import json
import plistlib
from pathlib import Path
import re
import runpy
import stat
import subprocess

GPU = Path(__file__).resolve().parents[2] / 'gpu' / 'ios26-screen-probe-foreground446'
FORMAT = runpy.run_path(str(Path(__file__).with_name('data_snapshot_format.py')))


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def replay_local_journal(image, out):
    mount = out / 'journal-replay-mount'
    mount.mkdir()
    clone = out / 'journal-replay.hfsx'
    if clone.exists():
        raise ValueError('Journal replay clone already exists')
    subprocess.run(['/bin/cp', '-c', image, clone], timeout=30, check=True)
    if image.samefile(clone) or clone.stat().st_size != image.stat().st_size:
        raise ValueError('Journal replay requires an independent local clone')
    clone.chmod(0o600)
    attach = ['/usr/bin/hdiutil', 'attach', '-imagekey', 'diskimage-class=CRawDiskImage',
              '-readwrite', '-nobrowse', '-owners', 'on', '-mountpoint', mount, '-plist', clone]
    rows = plistlib.loads(subprocess.check_output(attach, timeout=90))['system-entities']
    devices = {row['dev-entry'] for row in rows if 'dev-entry' in row}
    try:
        if not any(row.get('mount-point') == str(mount) for row in rows):
            raise ValueError('The local journal clone was not mounted')
        disk = plistlib.loads(subprocess.check_output(['/usr/sbin/diskutil', 'info', '-plist', mount], timeout=20))
        if disk.get('BusProtocol') != 'Disk Image' or disk.get('MountPoint') != str(mount):
            raise ValueError('Journal replay selected an unexpected mount')
    finally:
        subprocess.run(['/usr/bin/hdiutil', 'detach', min(devices, key=len)], check=True, timeout=30)
    clone.chmod(0o400)
    return clone


def disk_plist(*command):
    return plistlib.loads(subprocess.check_output(command, timeout=60))


@contextmanager
def apfs_image(image, mount, binding, *, owners=True):
    mount.mkdir()
    hdi, disk = '/usr/bin/hdiutil', '/usr/sbin/diskutil'
    entities = disk_plist(hdi, 'attach', '-imagekey', 'diskimage-class=CRawDiskImage',
                          '-readonly', '-noautofsck', '-nobrowse', '-owners', 'on' if owners else 'off',
                          '-mountpoint', mount, '-plist', image)['system-entities']
    whole = entities[0]['dev-entry']
    try:
        backing = [row for row in disk_plist(hdi, 'info', '-plist')['images']
                   if Path(row['image-path']).resolve() == image and
                   any(r.get('dev-entry') == whole for r in row['system-entities'])]
        if len(backing) != 1:
            raise ValueError('Attached disk does not uniquely identify the captured image')
        node, = [row['dev-entry'] for row in entities if row.get('mount-point') == str(mount)]
        info = disk_plist(disk, 'info', '-plist', mount)
        physical = disk_plist(disk, 'info', '-plist', whole)
        if (not re.fullmatch(r'/dev/disk[0-9]+', whole) or not physical['WholeDisk']
                or physical['DeviceNode'] != whole or physical['BusProtocol'] != 'Disk Image'
                or physical['Writable'] or info['DeviceNode'] != node or info['MountPoint'] != str(mount)
                or info['FilesystemType'] != 'apfs' or info['Writable']
                or info['VolumeUUID'] != binding['volume_uuid']):
            raise ValueError('Mounted snapshot is not the selected read-only APFS volume')
        container, = [c for c in disk_plist(disk, 'apfs', 'list', '-plist')['Containers']
                      if [p['DeviceIdentifier'] for p in c['PhysicalStores']] == [Path(whole).name]]
        if not any(v['DeviceIdentifier'] == Path(node).name and v['APFSVolumeUUID'] == binding['volume_uuid']
                   for v in container['Volumes']):
            raise ValueError('Mounted Data volume does not belong to the captured physical store')
        yield mount
    finally:
        subprocess.run([hdi, 'detach', whole], check=True, timeout=45)


def file_witness(volume, name):
    relative = Path(name)
    if (relative.as_posix() != name or relative.is_absolute() or '..' in relative.parts
            or relative.parts[:1] != ('mobile',) or len(relative.parts) < 2):
        raise ValueError('Expected a canonical mobile-relative Data file')
    path = volume / relative
    if path.resolve() != path:
        raise ValueError('Unexpected symbolic link in Data witness path')
    try:
        info = path.lstat()
    except FileNotFoundError:
        return dict(path=name, present=False)
    if not stat.S_ISREG(info.st_mode) or info.st_size == 0:
        raise ValueError('Expected a nonempty regular Data witness file')
    return dict(path=name, present=True, bytes=info.st_size, sha256=digest(path))


def inspect_image(inspected, out, binding, mount_name, witness=None):
    def mounted(point, *, owners=True):
        if binding:
            return apfs_image(inspected, point, binding, owners=owners)
        return runpy.run_path(str(GPU / 'stage-root.py'))['donor_image'](inspected, point, owners=owners)

    with mounted(out / mount_name) as volume:
        stamp = volume / '.zorn26-template-v1'
        info = stamp.lstat()
        if (not stat.S_ISREG(info.st_mode) or info.st_uid != 0
                or stat.S_IMODE(info.st_mode) != 0o600):
            raise ValueError('Persistent template stamp identity differs')
    # The phone's stamp is root-owned 0600. Check that on the ownership-
    # preserving mount above, then read our local copy with ownership ignored.
    with mounted(out / (mount_name + '-contents'), owners=False) as volume:
        stamp = volume / '.zorn26-template-v1'
        contents = stamp.read_bytes()
        if contents != b'K80 23G90 Data v1\n':
            raise ValueError('Persistent template stamp contents differ')
        observed = file_witness(volume, witness) if witness else None
        container_ids = set()
        for name in ('mobile/Containers/Data/Application', 'mobile/Containers/Shared/AppGroup'):
            directory = volume / name
            if directory.resolve() != directory or not directory.is_dir():
                continue
            for child in directory.iterdir():
                if (re.fullmatch(r'[0-9a-fA-F]{8}(?:-[0-9a-fA-F]{4}){3}-[0-9a-fA-F]{12}', child.name)
                        and stat.S_ISDIR(child.lstat().st_mode)):
                    container_ids.add(hashlib.sha256(f'{name}/{child.name.lower()}'.encode()).hexdigest())
        for name in ('mobile/Library', 'db/diagnostics', 'tmp'):
            node = volume / name
            if node.resolve() != node or not stat.S_ISDIR(node.lstat().st_mode):
                raise ValueError('Missing expected K80 Data directory: ' + name)
        if binding:
            buddy = volume / 'mobile/Library/Preferences/com.apple.purplebuddy.plist'
            if buddy.resolve(strict=True) != buddy:
                raise ValueError('Unexpected setup preference path')
            flags = plistlib.loads(buddy.read_bytes())
            if flags.get('SetupDone') is not True or flags.get('SetupFinishedAllSteps') is not True:
                raise ValueError('Retained APFS snapshot lost its setup completion flags')
    result = dict(marker_sha256=hashlib.sha256(contents).hexdigest(), marker_inode=info.st_ino,
                  marker_birthtime=info.st_birthtime, marker_mtime=info.st_mtime, marker_size=info.st_size,
                  read_only_mount=True, container_id_hashes=sorted(container_ids))
    if binding:
        result.update(retained_apfs=binding, skipsetup=True)
    if observed is not None:
        result['file_witness'] = observed
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('snapshot', type=Path)
    parser.add_argument('--witness', help='session file relative to Data, e.g. mobile/Library/example')
    parser.add_argument('--replay-local-journal', action='store_true',
                        help='replay a dirty HFSX journal on an independent local copy')
    args = parser.parse_args()
    receipt = args.snapshot.resolve(strict=True)
    data = json.loads(receipt.read_text())
    out = receipt.parent
    image = FORMAT['checked_image'](receipt, data, 4 << 30)
    binding = FORMAT['apfs_identity'](data.get('retained_apfs'))
    if binding and args.replay_local_journal:
        parser.error('--replay-local-journal applies to HFSX')
    if digest(image) != data['image_sha256']:
        raise ValueError('Snapshot content differs from the recovery readback')
    inspected = replay_local_journal(image, out) if args.replay_local_journal else image
    result = inspect_image(inspected, out, binding, 'replayed-readonly' if args.replay_local_journal else 'readonly',
                           args.witness)
    if digest(image) != data['image_sha256']:
        raise ValueError('The local snapshot changed during inspection')
    result.update(image_sha256=data['image_sha256'], inspected_image_sha256=digest(inspected),
                  journal_replay_on_local_clone=args.replay_local_journal, run=data['run'],
                  overlay_pages=data['page_count'])
    with (out / 'template-proof.json').open('x') as stream:
        json.dump(result, stream, indent=2)
        stream.write('\n')
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
