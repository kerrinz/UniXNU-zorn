#!/usr/bin/env python3
"""Enable native usermanagerd debug logging on an independent, read-only root.

This changes a logging configuration, not usermanagerd code or privacy settings.
Reference: https://developer.apple.com/documentation/os/customizing-logging-behavior-while-debugging
The original 23G90 containermanager profile independently uses this Level schema.
"""

import argparse
import copy
import os
import json
from pathlib import Path
import plistlib
import runpy
import stat
import subprocess

HERE = Path(__file__).resolve().parent
GPU = HERE.parents[1] / 'gpu/ios26-screen-probe-foreground446'
PROFILE = 'System/Library/Preferences/Logging/Subsystems/com.apple.usermanagerd.plist'
OTHER_PROFILE = 'System/Library/Preferences/Logging/Subsystems/com.apple.bubbled.plist'
SCHEMA_REFERENCE = 'System/Library/Preferences/Logging/Subsystems/com.apple.containermanager.plist'
CACHE = 'System/Library/xpc/launchd.plist'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, required=True)
    parser.add_argument('--hfs-source', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    mount_image = runpy.run_path(str(GPU / 'stage-root.py'))['donor_image']
    pin = runpy.run_path(str(GPU.with_name('ios26-screen-probe-window2') / 'build-pair.py'))['pin']
    root = json.loads(args.root.read_text())
    original = Path(root['candidate']['path'])
    if (not root['passed'] or not root['filesystem_verified'] or root['root_installed']
            or original.resolve(strict=True) != original or original.stat().st_mode & 0o222
            or pin(original) != root['candidate']):
        raise ValueError('Expected the exact immutable verified native root')
    out = args.out.resolve()
    out.mkdir()
    commands = out / 'commands.jsonl'

    def run(*command, timeout=90):
        command = list(map(str, command))
        result = subprocess.run(command, capture_output=True, text=True, timeout=timeout)
        with commands.open('a') as log:
            log.write(json.dumps(dict(command=command, exit=result.returncode,
                                     stdout=result.stdout, stderr=result.stderr)) + '\n')
        result.check_returncode()
        return result.stdout

    def metadata(path):
        info = path.stat()
        if path.resolve(strict=True) != path or not stat.S_ISREG(info.st_mode):
            raise ValueError(f'Expected an ordinary image file: {path}')
        return [info.st_ino, stat.S_IMODE(info.st_mode), info.st_uid, info.st_gid,
                info.st_nlink, info.st_flags]

    protected_names = {*root['protected_boot_files'], CACHE, SCHEMA_REFERENCE}

    def protected(volume):
        return {name: dict(sha256=pin(volume / name)['sha256'], metadata=metadata(volume / name))
                for name in sorted(protected_names)}

    with mount_image(original, out / 'source-ro') as volume:
        node = volume / PROFILE
        before = node.read_bytes()
        value = plistlib.loads(before)
        if value != {'legacy': {'Default-Privacy-Setting': 'Public'}}:
            raise ValueError('The original 23G90 native profile differs')
        schema = plistlib.loads((volume / SCHEMA_REFERENCE).read_bytes())
        if schema['DEFAULT-OPTIONS']['Level'] != {'Enable': 'Info', 'Persist': 'Info'}:
            raise ValueError('The original native logging schema differs')
        profile_stat = metadata(node)
        if profile_stat[1:4] != [0o644, 0, 0] or profile_stat[5] != 0:
            raise ValueError('Unexpected native profile ownership or flags')
        # Stock 23G90 deduplicates this plist with a DIFFERENT subsystem.
        # Replace only usermanagerd's directory entry using the host HFS driver;
        # editing the shared inode would also enable unrelated bubbled logging.
        other_stat = metadata(volume / OTHER_PROFILE)
        if profile_stat != other_stat or profile_stat[4] != 2:
            raise ValueError('Expected the two known stock configuration hard links')
        protected_before = protected(volume)
        (out / 'original-profile.plist').write_bytes(before)
        (out / 'schema-reference.plist').write_bytes((volume / SCHEMA_REFERENCE).read_bytes())
    updated = copy.deepcopy(value)
    updated['DEFAULT-OPTIONS'] = {'Level': {'Enable': 'Debug', 'Persist': 'Debug'}}
    replacement = out / 'com.apple.usermanagerd.plist'
    replacement.write_bytes(plistlib.dumps(updated, fmt=plistlib.FMT_XML, sort_keys=False))
    revision = runpy.run_path(str(GPU / 'compose-root.py'))['REVISION']
    source = args.hfs_source.resolve(strict=True)
    if (run('git', '-C', source, 'rev-parse', 'HEAD').strip() != revision
            or run('git', '-C', source, 'status', '--porcelain', '--untracked-files=no')):
        raise ValueError('Expected the clean pinned public HFS source')
    build = out / 'hfs-tools'
    run('cmake', '-S', source, '-B', build, '-DCMAKE_POLICY_VERSION_MINIMUM=3.5',
        '-DCMAKE_C_FLAGS=-Wno-error=implicit-function-declaration')
    run('cmake', '--build', build, '--target', 'hfsplus', '--parallel', '4', timeout=180)
    owner_source = HERE.with_name('ios26-stock-app-view') / 'set-bundle-owners.c'
    owner_tool = out / 'set-profile-owner'
    run('xcrun', 'clang', '-std=gnu17', '-Wall', '-Wextra', '-Werror', '-O2',
        '-I', source / 'includes', owner_source, build / 'hfs/libhfs.a',
        build / 'common/libcommon.a', '-lz', '-o', owner_tool)
    candidate = out / 'ios26-root-native-session-logging.UNSELECTED.hfsx'
    run('/bin/cp', '-c', original, candidate)
    if original.samefile(candidate) or candidate.stat().st_size != original.stat().st_size:
        raise ValueError('Expected an independent equal-size local clone')
    candidate.chmod(0o600)
    rw_mount = out / 'candidate-rw'
    rw_mount.mkdir()
    devices = set()
    try:
        attachment = plistlib.loads(subprocess.check_output([
            '/usr/bin/hdiutil', 'attach', '-imagekey', 'diskimage-class=CRawDiskImage',
            '-readwrite', '-nobrowse', '-owners', 'off', '-mountpoint', rw_mount,
            '-plist', candidate], timeout=60))
        devices = {r['dev-entry'] for r in attachment['system-entities'] if 'dev-entry' in r}
        (out / 'local-write-attachment.json').write_text(json.dumps(attachment, indent=2) + '\n')
        identity = plistlib.loads(subprocess.check_output(
            ['/usr/sbin/diskutil', 'info', '-plist', rw_mount], timeout=20))
        if (identity.get('BusProtocol') != 'Disk Image' or identity.get('Writable') is not True
                or identity.get('MountPoint') != str(rw_mount)):
            raise ValueError('Expected only the independent writable local disk image')
        node = rw_mount / PROFILE
        if node.read_bytes() != before or node.is_symlink():
            raise ValueError('Candidate profile differs before replacement')
        temporary = node.with_name(node.name + '.zorn-new')
        with temporary.open('xb') as stream:
            stream.write(replacement.read_bytes())
            stream.flush()
            os.fchmod(stream.fileno(), 0o644)
            os.fsync(stream.fileno())
        os.replace(temporary, node)
    finally:
        if devices:
            run('/usr/bin/hdiutil', 'detach', min(devices, key=len), timeout=30)
        candidate.chmod(0o400)
    # New native HFS directory entries belong to the host user. Restore the
    # exact original numeric owner with the existing bounded catalog editor.
    candidate.chmod(0o600)
    try:
        result = subprocess.run([owner_tool, candidate], input='/' + PROFILE + '\n',
                                text=True, capture_output=True, timeout=60)
        with commands.open('a') as log:
            log.write(json.dumps(dict(command=[str(owner_tool), str(candidate)],
                                     stdin='/' + PROFILE + '\n', exit=result.returncode,
                                     stdout=result.stdout, stderr=result.stderr)) + '\n')
        result.check_returncode()
    finally:
        candidate.chmod(0o400)
    with mount_image(candidate, out / 'candidate-ro') as volume:
        after_stat = metadata(volume / PROFILE)
        if (after_stat[0] == profile_stat[0] or after_stat[1:] != [0o644, 0, 0, 1, 0]
                or (volume / PROFILE).read_bytes() != replacement.read_bytes()):
            raise ValueError('Native profile was not replaced independently with original permissions')
        other_after = metadata(volume / OTHER_PROFILE)
        expected_other = other_stat.copy()
        expected_other[4] = 1
        if other_after != expected_other or (volume / OTHER_PROFILE).read_bytes() != before:
            raise ValueError('The unrelated stock subsystem profile changed')
        if protected(volume) != protected_before:
            raise ValueError('Protected native boot/GPU assets changed')
        run('/usr/bin/codesign', '--verify', '--strict', '--detached',
            volume / (CACHE + '.sig'), volume / CACHE)
        (out / 'volume-info.plist').write_bytes(subprocess.check_output(
            ['/usr/sbin/diskutil', 'info', '-plist', volume], timeout=20))
        run('/usr/sbin/diskutil', 'verifyVolume', volume, timeout=180)
    if pin(original) != root['candidate']:
        raise ValueError('Original image changed')
    result = dict(passed=True, filesystem_verified=True, root_installed=False,
                  phone_access=False, runtime_verified=False, donor=root['donor'],
                  previous=root['candidate'], candidate=pin(candidate),
                  source_composition=pin(args.root), profile=PROFILE, previous_hard_link=OTHER_PROFILE,
                  original_metadata=profile_stat, updated_metadata=after_stat,
                  unrelated_profile_metadata=other_after, original_profile=pin(out / 'original-profile.plist'),
                  updated_profile=pin(replacement), schema_reference=pin(out / 'schema-reference.plist'),
                  privacy_unchanged=True, executable_changes=False,
                  protected_boot_files=root['protected_boot_files'], protected_files=protected_before,
                  hfs_revision=revision, owner_tool=pin(owner_tool), owner_source=pin(owner_source),
                  host_version=run('/usr/bin/sw_vers'), image_tool=pin(Path('/usr/bin/hdiutil')),
                  composer=pin(Path(__file__)), commands=pin(commands))
    (out / 'compose-receipt.json').write_text(json.dumps(result, indent=2) + '\n')
    print(out / 'compose-receipt.json', flush=True)


if __name__ == '__main__':
    main()
