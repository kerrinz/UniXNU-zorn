#!/usr/bin/env python3
"""Restore the stock 23G90 launchd cache on a separate K80 HFSX clone."""

import argparse
import json
from pathlib import Path
import runpy
import stat
import subprocess

HERE = Path(__file__).resolve().parent
GPU = HERE.parents[1] / 'gpu/ios26-screen-probe-foreground446'
CACHE = 'System/Library/xpc/launchd.plist'
SIGNATURE = CACHE + '.sig'
CACHE_SHA256 = 'fbad7295737296e84cd378a0d1ebceb01721ab1c1c8e37e2f416e86b582c47f1'
SIGNATURE_SHA256 = 'f5d3c91b969828eb7d53e93f8c28b7e97f422bbb25020263171189c6f2c9329f'
BOOT_FILES = (
    SIGNATURE,
    'sbin/launchd',
    'sbin/launchd.ios',
    'usr/libexec/launchd_cache_loader',
    'redwood/etc/rc',
    'redwood/sbin/init',
    'System/Library/Extensions/NativeAdrenoMetal.clients',
)


def verify_signature(cache, signature):
    subprocess.run(['/usr/bin/codesign', '--verify', '--strict', '--detached', signature, cache],
                   check=True, timeout=30)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, required=True, help='Verified app-ownership composition receipt')
    parser.add_argument('--stock-assets', type=Path, required=True, help='Raw cache and signature from the stock 23G90 OS')
    parser.add_argument('--hfs-source', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()

    stage = runpy.run_path(str(GPU / 'stage-root.py'))
    mount_image = stage['donor_image']
    pin = runpy.run_path(str(GPU.with_name('ios26-screen-probe-window2') / 'build-pair.py'))['pin']
    root = json.loads(args.root.read_text())
    original = Path(root['candidate']['path'])
    if (not root['passed'] or not root['filesystem_verified'] or root['root_installed']
            or pin(original) != root['candidate'] or original.stat().st_mode & 0o222):
        raise ValueError('Expected the exact verified immutable K80 app-ownership root')

    stock = args.stock_assets.resolve(strict=True)
    cache, signature = stock / 'launchd.plist', stock / 'launchd.plist.sig'
    for path, digest in ((cache, CACHE_SHA256), (signature, SIGNATURE_SHA256)):
        if not path.is_file() or path.resolve(strict=True) != path or pin(path)['sha256'] != digest:
            raise ValueError(f'Expected the original 23G90 asset: {path.name}')
    verify_signature(cache, signature)

    out = args.out.resolve()
    out.mkdir()

    def inspect(volume):
        records = {}
        for name in BOOT_FILES:
            path = volume / name
            info = path.stat()
            if path.resolve(strict=True) != path or not stat.S_ISREG(info.st_mode):
                raise ValueError(f'Expected a regular boot file: {name}')
            records[name] = (pin(path)['sha256'], stat.S_IMODE(info.st_mode), info.st_uid, info.st_gid)
        return records

    with mount_image(original, out / 'source-ro') as volume:
        node = volume / CACHE
        if node.exists() or node.is_symlink():
            raise ValueError('The candidate already has a launchd cache')
        protected = inspect(volume)
        if protected[SIGNATURE][0] != SIGNATURE_SHA256:
            raise ValueError('The existing detached signature differs from stock 23G90')
        directory = node.parent.stat()
        if node.parent.resolve(strict=True) != node.parent or directory.st_uid != 0:
            raise ValueError('The stock cache directory must belong to root')

    hfs = runpy.run_path(str(GPU / 'compose-root.py'))
    upstream = args.hfs_source.resolve(strict=True)
    git = ['git', '-C', str(upstream)]
    def git_value(*command):
        return subprocess.check_output([*git, *command], text=True, timeout=20).strip()

    if (git_value('rev-parse', 'HEAD') != hfs['REVISION']
            or git_value('status', '--porcelain', '--untracked-files=no')):
        raise ValueError('Expected the clean pinned HFS source')
    build = out / 'hfs-tools'
    subprocess.run(['cmake', '-S', upstream, '-B', build, '-DCMAKE_POLICY_VERSION_MINIMUM=3.5',
                    '-DCMAKE_C_FLAGS=-Wno-error=implicit-function-declaration'], check=True, timeout=90)
    subprocess.run(['cmake', '--build', build, '--target', 'hfsplus', '--parallel', '4'], check=True, timeout=180)
    updater = build / 'hfs/hfsplus'
    candidate = out / 'ios26-root-stock-launchd-cache.hfsx'
    subprocess.run(['/bin/cp', '-c', original, candidate], check=True, timeout=30)
    if original.samefile(candidate) or original.stat().st_size != candidate.stat().st_size:
        raise ValueError('Expected an independent equal-size HFSX clone')
    candidate.chmod(0o600)
    subprocess.run([updater, candidate, 'add', cache, '/' + CACHE], check=True, timeout=90)
    candidate.chmod(0o400)

    with mount_image(candidate, out / 'candidate-ro') as volume:
        restored = volume / CACHE
        info = restored.stat()
        if (restored.resolve(strict=True) != restored or not stat.S_ISREG(info.st_mode)
                or stat.S_IMODE(info.st_mode) != 0o644 or info.st_nlink != 1
                or (info.st_uid, info.st_gid) != (directory.st_uid, directory.st_gid)
                or pin(restored)['sha256'] != CACHE_SHA256 or inspect(volume) != protected):
            raise ValueError('The restored cache or existing boot files differ')
        verify_signature(restored, volume / SIGNATURE)
        disk = subprocess.check_output(['/usr/sbin/diskutil', 'info', '-plist', volume], timeout=20)
        (out / 'volume-info.plist').write_bytes(disk)
        subprocess.run(['/usr/sbin/diskutil', 'verifyVolume', volume], check=True, timeout=180)

    if pin(original) != root['candidate']:
        raise ValueError('The previous image changed')
    result = dict(passed=True, filesystem_verified=True, root_installed=False, phone_access=False,
                  donor=root['donor'], previous=root['candidate'], candidate=pin(candidate),
                  source_composition=pin(args.root), stock_cache=pin(cache), detached_signature=pin(signature),
                  owner=[info.st_uid, info.st_gid], protected_boot_files=protected,
                  hfs_source_revision=hfs['REVISION'], updater=pin(updater))
    (out / 'compose-receipt.json').write_text(json.dumps(result, indent=2) + '\n')


if __name__ == '__main__':
    main()
