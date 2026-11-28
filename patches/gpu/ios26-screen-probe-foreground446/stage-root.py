#!/usr/bin/env python3
"""Prepare a root-owned overlay using the exact read-only K80 donor image."""

import argparse
from contextlib import contextmanager
import io
import json
from pathlib import Path
import plistlib
import runpy
import stat
import subprocess
import tarfile


HERE = Path(__file__).resolve().parent
APP = 'Applications/ScreenProbe.app'
OPENER = 'redwood/sbin/zorn-open-screen-probe'
JOB = 'System/Library/LaunchDaemons/org.unixnu.zorn.screen-probe446.plist'
CACHE = 'System/Library/xpc/launchd.plist'
CLIENTS = 'System/Library/Extensions/NativeAdrenoMetal.clients'


@contextmanager
def donor_image(image, mount, *, owners=True):
    mount.mkdir()
    data = subprocess.check_output(['/usr/bin/hdiutil', 'attach', '-imagekey', 'diskimage-class=CRawDiskImage',
                                   '-readonly', '-nobrowse', '-owners', 'on' if owners else 'off', '-mountpoint', mount,
                                   '-plist', image], timeout=60)
    entities = plistlib.loads(data)['system-entities']
    devices = {row['dev-entry'] for row in entities if 'dev-entry' in row}
    try:
        entry, = [row for row in entities if row.get('mount-point') == str(mount)]
        identity = plistlib.loads(subprocess.check_output(['/usr/sbin/diskutil', 'info', '-plist', mount],
                                                         timeout=20))
        if (identity.get('BusProtocol') != 'Disk Image' or identity.get('MountPoint') != str(mount)
                or identity.get('Writable') is not False or not entry['dev-entry'] in devices):
            raise ValueError('The selected root is not an exact read-only local mount')
        yield mount
    finally:
        subprocess.run(['/usr/bin/hdiutil', 'detach', min(devices, key=len)], check=True, timeout=30)


def require_path(mount, relative, *, directory=False):
    path = mount / relative
    if path.resolve() != path or path.is_symlink():
        raise ValueError(f'Donor path crosses a symlink: {relative}')
    info = path.stat()
    expected = stat.S_ISDIR if directory else stat.S_ISREG
    group = 80 if relative == 'Applications' else 0
    if not expected(info.st_mode) or info.st_uid != 0 or info.st_gid != group:
        raise ValueError(f'Donor type or owner differs: {relative}')
    return path, stat.S_IMODE(info.st_mode)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--validated-boot-review', type=Path, required=True)
    parser.add_argument('--deployment', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    tools = runpy.run_path(str(HERE.with_name('ios26-screen-probe-window2') / 'build-pair.py'))
    pin, verify, load = (tools[name] for name in ('pin', 'verify', 'load'))

    def recorded(row):
        return verify(Path(row['path']), row)

    review = load(args.validated_boot_review)
    if review['version'] != 445 or review['allow_boot'] or not review['root_image']['supplied_full_hash_receipt_verified']:
        raise ValueError('Use the exact v445 offline root review')
    root = review['root_image']
    original = Path(root['image'])
    attrs = original.stat()
    if (attrs.st_size != 32 * 1024**3 or attrs.st_mode & 0o222 or original.resolve() != original
            or pin(original)['sha256'] != root['sha256']):
        raise ValueError('The immutable 32 GiB donor differs')
    artifact = load(args.deployment)
    pair = load(recorded(artifact['pair']))
    signed = pair['signed_files']['K80_arm64e']
    app_files = {name:recorded(item) for name, item in signed.items()}
    if set(app_files) != {'ScreenProbe', 'ScreenProbe.metallib', 'Info.plist', '_CodeSignature/CodeResources'}:
        raise ValueError('Unexpected signed application layout')
    opener, job = (recorded(artifact[name]) for name in ('opener', 'job'))
    metadata = plistlib.loads(app_files['Info.plist'].read_bytes())
    job_bytes = job.read_bytes()
    entry = plistlib.loads(job_bytes)
    if (metadata['CFBundleIdentifier'] != 'org.unixnu.screen-probe'
            or metadata['CFBundleExecutable'] != 'ScreenProbe'
            or entry['Label'] != Path(JOB).stem or entry['ProgramArguments'] != ['/' + OPENER]
            or entry['UserName'] != 'mobile' or entry['GroupName'] != 'mobile'
            or entry['RunAtLoad'] is not True or entry['KeepAlive'] is not False):
        raise ValueError('Unexpected bundle or startup identity')

    out = args.out.resolve()
    out.mkdir()
    updates = {}
    payload = {OPENER: (opener.read_bytes(), 0o755), JOB: (job_bytes, 0o644)}
    for name, path in app_files.items():
        payload[f'{APP}/{name}'] = path.read_bytes(), 0o755 if name == 'ScreenProbe' else 0o644
    with donor_image(original, out / 'donor-readonly') as mount:
        for relative in (str(Path(path).parent) for path in (APP, OPENER, JOB)):
            require_path(mount, relative, directory=True)
        for relative in (APP, OPENER, JOB):
            path = mount / relative
            if path.exists() or path.is_symlink():
                raise ValueError(f'Target already exists in the donor: {relative}')
        clients, clients_mode = require_path(mount, CLIENTS)
        if clients.read_bytes() != b'backboardd\n':
            raise ValueError('Unreviewed Metal client list')
        cache = mount / CACHE
        existing_jobs = None
        if cache.exists() or cache.is_symlink():
            cache, cache_mode = require_path(mount, CACHE)
            original_cache = plistlib.loads(cache.read_bytes())
            jobs = original_cache['LaunchDaemons']
            if ('/' + JOB in jobs or any(row.get('Label') == entry['Label'] for row in jobs.values()
                                        if isinstance(row, dict))):
                raise ValueError('Launcher is already in the donor cache')
            extended_cache = {**original_cache, 'LaunchDaemons': {**jobs, '/' + JOB: entry}}
            encoded = plistlib.dumps(extended_cache, fmt=plistlib.FMT_BINARY, sort_keys=False)
            if plistlib.loads(encoded) != extended_cache:
                raise ValueError('Launchd cache round-trip differs')
            updates[CACHE] = {k:v for k, v in pin(cache).items() if k != 'path'}
            payload[CACHE] = encoded, cache_mode
            existing_jobs = len(jobs)
        updates[CLIENTS] = {k:v for k, v in pin(clients).items() if k != 'path'}
        payload[CLIENTS] = b'backboardd\nScreenProbe\n', clients_mode
    after = original.stat()
    if (attrs.st_ino, attrs.st_size, attrs.st_mtime_ns, attrs.st_mode) != (
            after.st_ino, after.st_size, after.st_mtime_ns, after.st_mode):
        raise ValueError('Donor changed during preparation')

    overlay = out / 'screen-probe-root-overlay.tar'
    directories = (APP, APP + '/_CodeSignature')
    with tarfile.open(overlay, 'x', format=tarfile.USTAR_FORMAT) as archive:
        for name in directories:
            member = tarfile.TarInfo(name)
            member.mode = 0o755
            member.type = tarfile.DIRTYPE
            archive.addfile(member)
        for name, (data, mode) in sorted(payload.items()):
            member = tarfile.TarInfo(name)
            member.mode = mode
            member.size = len(data)
            archive.addfile(member, io.BytesIO(data))
    with tarfile.open(overlay, 'r:') as archive:
        if set(archive.getnames()) != set(directories) | payload.keys():
            raise ValueError('Unexpected overlay members')
        for member in archive.getmembers():
            if member.uid != 0 or member.gid != 0:
                raise ValueError('Unexpected numeric owner in overlay')
            if member.name in payload:
                data, mode = payload[member.name]
                if not member.isfile() or member.mode != mode or archive.extractfile(member).read() != data:
                    raise ValueError(f'Overlay member differs: {member.name}')
            elif not member.isdir() or member.mode != 0o755:
                raise ValueError('Unexpected overlay directory metadata')
    result = dict(overlay=pin(overlay), deployment=pin(args.deployment), application_pair=artifact['pair'],
                  donor_review=pin(args.validated_boot_review), donor_image=root, replaced_inputs=updates,
                  root_owned_regular_files=sorted(payload), root_owned_new_directories=list(directories),
                  donor_launchd_cache_present=existing_jobs is not None, preserved_launchd_entries=existing_jobs,
                  root_image_composed=False,
                  root_installed=False, foreground_verified=False, phone_access=False)
    (out / 'overlay-receipt.json').write_text(json.dumps(result, indent=2) + '\n')
    print(out / 'overlay-receipt.json')


if __name__ == '__main__':
    main()
