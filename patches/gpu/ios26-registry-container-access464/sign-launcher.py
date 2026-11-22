#!/usr/bin/env python3
"""Build the same bounded ScreenProbe launcher with its one MCM permission."""
import argparse
import hashlib
import json
from pathlib import Path
import plistlib
import shutil
import subprocess

PERMISSION = 'com.apple.private.MobileContainerManager.allowed'
REFERENCE_SHA = 'e5b450a5e74e612fa7a5bd322abfa6bb2d485b44ba2d7891ba086bda2f91607e'
REFERENCE = 'https://github.com/ProcursusTeam/uikittools-ng/blob/6b84d79261186d070b54efa9a39850f108b52239/uicache.plist'
DELTA = Path(__file__).with_name('candidate.patch').resolve()


def pin(path):
    path = Path(path).resolve(strict=True)
    return dict(path=str(path), bytes=path.stat().st_size,
                sha256=hashlib.sha256(path.read_bytes()).hexdigest())


def checked_path(record):
    path = Path(record['path'])
    if pin(path) != record:
        raise ValueError(f'Input changed: {path}')
    return path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--deployment', type=Path, required=True)
    parser.add_argument('--reference', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    deployment = json.loads(args.deployment.read_bytes())
    if deployment['root_installed'] or deployment['phone_access']:
        raise ValueError('Expected an offline launcher deployment')
    old = checked_path(deployment['entitlements'])
    source = checked_path(deployment['opener_source'])
    prior = checked_path(deployment['opener'])
    checked_path(deployment['job'])
    checked_path(deployment['pair'])
    if (pin(args.reference)['sha256'] != REFERENCE_SHA or
            plistlib.loads(args.reference.read_bytes(), fmt=plistlib.FMT_XML).get(PERMISSION) is not True):
        raise ValueError('Pinned MCM reference differs')
    previous_entitlements = plistlib.loads(old.read_bytes())
    if previous_entitlements != {'com.apple.lsapplicationworkspace.rebuildappdatabases': True,
                                 'com.apple.springboard.launchapplications': True}:
        raise ValueError('Unexpected original signing scope')
    expected = previous_entitlements | {PERMISSION: True}
    out = args.out.resolve()
    out.mkdir()
    reference = out / 'uicache-reference.plist'
    shutil.copyfile(args.reference, reference)
    entitlements = out / 'opener.entitlements.plist'
    shutil.copyfile(old, entitlements)
    subprocess.run(['git', 'apply', '--whitespace=error', DELTA], cwd=out, check=True)
    if plistlib.loads(entitlements.read_bytes()) != expected:
        raise ValueError('Candidate signing recipe changes more than the selected permission')
    binary = out / prior.name
    compile_cmd = deployment['opener_compile'][:-1] + [str(binary)]
    if (deployment['opener_compile'][-1] != str(prior) or str(source) not in compile_cmd or
            'arm64e-apple-ios26.0' not in compile_cmd):
        raise ValueError('Unexpected original ARM64e compilation')
    subprocess.run(compile_cmd, check=True)
    sign = ['/usr/bin/codesign', '--force', '--sign', '-', '--timestamp=none', '--entitlements',
            str(entitlements), str(binary)]
    subprocess.run(sign, check=True)
    subprocess.run(['/usr/bin/codesign', '--verify', '--strict', binary], check=True)
    embedded = subprocess.run(['/usr/bin/codesign', '-d', '--entitlements', ':-', '--xml', binary],
                              check=True, capture_output=True).stdout
    if plistlib.loads(embedded) != expected:
        raise ValueError('Embedded entitlements differ')
    build = dict(parent=pin(args.deployment), reference=pin(reference), reference_url=REFERENCE, patch=pin(DELTA),
                 source=pin(source), opener=pin(binary), entitlements=pin(entitlements),
                 checked_embedded_permission=PERMISSION, compile=compile_cmd, sign=sign,
                 phone_access=False, root_installed=False)
    deployment.update(opener=build['opener'], entitlements=build['entitlements'],
                      opener_compile=compile_cmd, opener_sign=sign)
    for name, value in [('launcher-build.json', build), ('deployment.json', deployment)]:
        with (out / name).open('x') as stream:
            json.dump(value, stream, indent=2)
            stream.write('\n')


if __name__ == '__main__':
    main()
