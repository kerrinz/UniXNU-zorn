#!/usr/bin/env python3
"""Prepare a host-only same-build migration comparison from a populated K80 Data snapshot."""
import argparse
import json
import os
from pathlib import Path
import plistlib
import runpy
import subprocess

HERE = Path(__file__).resolve().parent
CONTROL = runpy.run_path(str(HERE / 'compose-placeholder-control.py'))
PIN = CONTROL['pin']
NAMES = ('com.apple.migration.plist', 'com.apple.DataMigration.plist',
         'ByHost/com.apple.migration..plist', 'ByHost/com.apple.migration.plist',
         'ByHost/com.apple.DataMigration..plist', 'ByHost/com.apple.DataMigration.plist')
PREFS = [f'{user}/Library/Preferences/{name}' for user in ('root', 'mobile') for name in NAMES]
SETUP = 'mobile/Library/Preferences/com.apple.purplebuddy.plist'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--snapshot', required=True, type=Path, help='verified template-proof.json')
    parser.add_argument('--out', required=True, type=Path)
    parser.add_argument('--clear-cached-disposition', action='store_true',
                        help='also clear the verified same-build disposition on the independent host copy')
    args = parser.parse_args()
    proof = json.loads(args.snapshot.read_text())
    source = args.snapshot.resolve().parent / 'journal-replay.hfsx'
    if (not proof['read_only_mount'] or not proof['journal_replay_on_local_clone'] or
            source.is_symlink() or source.stat().st_mode & 0o222 or
            PIN(source)['sha256'] != proof['inspected_image_sha256']):
        raise ValueError('Expected an immutable journal-replayed recovery snapshot')
    out = args.out.resolve()
    out.mkdir()
    target = out / 'migration-data.hfsx'
    subprocess.run(['/bin/cp', '-c', source, target], check=True)
    if target.samefile(source):
        raise ValueError('Expected an independent clone')
    target.chmod(0o600)
    changes = {}
    expected = {}
    with CONTROL['writable_clone'](target, out / 'clone-rw') as volume:
        setup = PIN(volume / SETUP)['sha256']
        for rel in PREFS:
            path = volume / rel
            if path.resolve() != path or not path.is_file():
                raise ValueError('Unexpected preference path: ' + rel)
            before = plistlib.loads(path.read_bytes())
            if before.get('LastSystemVersion') != '23G90' or before.get('DMLastMigrationResults') != {
                    'success': True, 'buildVersion': '20F66'}:
                raise ValueError('Unrecognized seeded migration history: ' + rel)
            expected[rel] = {key: value for key, value in before.items() if key != 'LastSystemVersion'}
            removed = ['LastSystemVersion']
            if args.clear_cached_disposition and rel == 'mobile/Library/Preferences/com.apple.migration.plist':
                disposition = before.get('DMUserDataDisposition')
                if (not isinstance(disposition, dict) or
                        any(disposition.get(k) != '23G90' for k in
                            ('LastSystemVersion', 'previousBuildVersion', 'buildVersion')) or
                        disposition.get('SyntheticDidUpgrade') is not False or
                        disposition.get('DMLastMigrationResults') != before['DMLastMigrationResults']):
                    raise ValueError('Expected the captured same-build disposition')
                del expected[rel]['DMUserDataDisposition']
                removed.append('DMUserDataDisposition')
            changes[rel] = dict(before=PIN(path)['sha256'], inode=path.stat().st_ino, removed=removed)
        for rel in PREFS:
            with (volume / rel).open('wb') as stream:
                plistlib.dump(expected[rel], stream, fmt=plistlib.FMT_BINARY)
                stream.flush()
                os.fsync(stream.fileno())
    target.chmod(0o400)
    with CONTROL['MOUNTS']['donor_image'](target, out / 'control-ro', owners=False) as volume:
        for rel, values in expected.items():
            path = volume / rel
            if plistlib.loads(path.read_bytes()) != values or path.stat().st_ino != changes[rel]['inode']:
                raise ValueError('Migration preference readback failed: ' + rel)
            changes[rel]['after'] = PIN(path)['sha256']
        if PIN(volume / SETUP)['sha256'] != setup:
            raise ValueError('Setup preference changed')
        subprocess.run(['/usr/sbin/diskutil', 'verifyVolume', volume], check=True)
    if PIN(source)['sha256'] != proof['inspected_image_sha256']:
        raise ValueError('Snapshot changed during composition')
    result = dict(snapshot=PIN(args.snapshot.resolve()), candidate=PIN(target),
                  changes=changes, setup_sha256=setup, device_runs=0)
    (out / 'control.json').write_text(json.dumps(result, indent=2) + '\n')


if __name__ == '__main__':
    main()
