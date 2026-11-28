#!/usr/bin/env python3
"""Match the root-owned system app metadata on an independent local HFSX clone."""

import argparse
import hashlib
import json
from pathlib import Path
import runpy
import subprocess

HERE = Path(__file__).resolve().parent
TOOLS = runpy.run_path(str(HERE/'compose-root.py'))
CONTROL = TOOLS['CONTROL']
REGISTRAR = runpy.run_path(str(HERE.parents[1]/'ios26/userland/builtin-apps/compose-registrar.py'))
pin = CONTROL['pin']


def inventory(volume):
    contents, owners = {}, {}
    for name in CONTROL['APPS']:
        bundle = volume/'Applications'/name
        for entry in [bundle, *sorted(bundle.rglob('*'))]:
            path = '/' + entry.relative_to(volume).as_posix()
            st = entry.lstat()
            if entry.is_symlink():
                digest = str(entry.readlink())
            else:
                if entry.resolve() != entry or '\n' in path or '\r' in path:
                    raise ValueError(f'Unexpected bundle path: {path}')
                owners[path] = [st.st_uid, st.st_gid]
                digest = pin(entry)['sha256'] if entry.is_file() else None
            contents[path] = (st.st_ino, st.st_mode, st.st_flags, digest)
    return contents, owners


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--persistent-root', type=Path, required=True)
    parser.add_argument('--hfs', type=Path, required=True)
    parser.add_argument('--hfs-build', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    base = json.loads(args.persistent_root.read_text())
    original = Path(base['candidate']['path'])
    if not base['filesystem_verified'] or pin(original) != base['candidate'] or original.stat().st_mode & 0o222:
        raise ValueError('Expected the exact verified immutable K80 Data root')
    REGISTRAR['verify_source'](args.hfs, REGISTRAR['HFS'], ['hfs', 'common', 'includes'])
    out = args.out.resolve()
    out.mkdir()
    with TOOLS['mount_readonly'](original, out/'original-ro') as mount:
        reference = (mount/'Applications/Preferences.app').stat()
        if (reference.st_uid, reference.st_gid) != (0, 80):
            raise ValueError('Unexpected Settings bundle ownership')
        apps = CONTROL['inspect'](mount, CONTROL['PLACEHOLDERS'])
        contents, owners = inventory(mount)
    if not owners or all(owner == [0, 80] for owner in owners.values()):
        raise ValueError('No bundle ownership changes are needed')
    tool = out/'set-bundle-owners'
    source = HERE/'set-bundle-owners.c'
    subprocess.run(['xcrun', 'clang', '-std=gnu17', '-Wall', '-Wextra', '-Werror', '-O2',
                    '-I', args.hfs/'includes', source, args.hfs_build/'hfs/libhfs.a',
                    args.hfs_build/'common/libcommon.a', '-lz', '-o', tool], check=True, timeout=60)
    target = out/'ios26-root-native-owned-apps.hfsx'
    subprocess.run(['/bin/cp', '-c', original, target], check=True, timeout=60)
    if original.samefile(target) or target.stat().st_size != original.stat().st_size:
        raise ValueError('Expected an independent offline root clone')
    target.chmod(0o600)
    manifest = '\n'.join(owners) + '\n'
    subprocess.run([tool, target], input=manifest, text=True, check=True, timeout=180)
    target.chmod(0o400)
    with TOOLS['mount_readonly'](target, out/'candidate-ro') as mount:
        updated, updated_owners = inventory(mount)
        if updated != contents or updated_owners != {k: [0, 80] for k in owners}:
            raise ValueError('Bundle ownership verification or content preservation failed')
        subprocess.run(['/usr/sbin/diskutil', 'verifyVolume', mount], check=True, timeout=120)
    if pin(original) != base['candidate']:
        raise ValueError('Original root changed')
    result = dict(passed=True, filesystem_verified=True, root_installed=False,
                  donor=base['donor'], previous=base['candidate'], candidate=pin(target),
                  app_input=apps, owned_bundle_entries=len(owners), root_owner=[0, 80],
                  metadata_only=True, manifest_sha256=hashlib.sha256(manifest.encode()).hexdigest(),
                  hfs_revision=REGISTRAR['HFS'], tool_source=pin(source), tool=pin(tool))
    (out/'compose-receipt.json').write_text(json.dumps(result, indent=2)+'\n')


if __name__ == '__main__':
    main()
