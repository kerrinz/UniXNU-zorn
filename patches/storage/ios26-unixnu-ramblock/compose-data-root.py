#!/usr/bin/env python3
"""Compose a transient root with only the signed K80 persistent Data PID 1 replaced."""
import argparse
import hashlib
import json
from pathlib import Path
import runpy
import subprocess
import tarfile

HERE = Path(__file__).resolve().parent
MOD = runpy.run_path(str(HERE / 'build-writable.py'))
GPU = HERE.parents[1] / 'gpu' / 'ios26-screen-probe-foreground446'
BASE = runpy.run_path(str(GPU / 'compose-root.py'))
MOUNTS = runpy.run_path(str(GPU / 'stage-root.py'))
PID1 = 'redwood/sbin/init'
BASE_PID1 = 'dd35962848fa16c8ec112a1efa7fd11fe1ffba298985ecea56b5605f71047715'


def pin(path):
    return dict(MOD['BUILD']['file_pin'](path), bytes=path.stat().st_size)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--boot-root', type=Path, required=True, help='read-overlay receipt for the selected root')
    parser.add_argument('--boot-pages', type=Path, required=True, help='existing root page table from the selected kernel')
    parser.add_argument('--native-window', type=Path, required=True)
    parser.add_argument('--init', type=Path, required=True, help='build-data-init.py receipt')
    parser.add_argument('--previous-init', type=Path,
                        help='build-data-init.py receipt when the existing root already has a persistent init')
    parser.add_argument('--hfs-source', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir()
    generate = runpy.run_path(str(GPU.with_name('ios26-screen-probe-ram-root447') / 'generate-read-pages.py'))['generate']
    boot = json.loads(args.boot_root.read_text())
    reproduced = out / 'prior-root-pages.inc'
    generate(args.boot_root, hashlib.sha256(args.boot_root.read_bytes()).hexdigest(),
             args.native_window, reproduced)
    if pin(reproduced)['sha256'] != pin(args.boot_pages)['sha256']:
        raise ValueError('Reference root overlay differs from the selected kernel')

    previous = Path(boot['candidate']['path'])
    if pin(previous) != boot['candidate'] or previous.stat().st_mode & 0o222:
        raise ValueError('Exact immutable root from the selected overlay is required')
    init_receipt = json.loads(args.init.read_text())
    init = init_receipt['init']
    payload = Path(init['path'])
    if MOD['BUILD']['file_pin'](payload) != init:
        raise ValueError('New signed PID 1 differs')
    previous_identity = BASE_PID1
    if args.previous_init:
        prior = json.loads(args.previous_init.read_text())['init']
        if MOD['BUILD']['file_pin'](Path(prior['path'])) != prior:
            raise ValueError('Previous signed PID 1 receipt differs')
        previous_identity = prior['sha256']
    subprocess.run(['/usr/bin/codesign', '--verify', '--strict', payload], check=True)

    with MOUNTS['donor_image'](previous, out / 'previous-ro') as mount:
        original, previous_mode = MOUNTS['require_path'](mount, PID1)
        st = original.stat()
        if previous_mode != 0o755 or pin(original)['sha256'] != previous_identity or st.st_nlink != 1:
            raise ValueError('Unexpected existing K80 PID 1 identity')
        prior_stat = (st.st_ino, st.st_uid, st.st_gid, st.st_nlink, st.st_flags)
        boot_support = {name: pin(mount / name)['sha256'] for name in (
            'redwood/etc/rc', 'redwood/etc/var.skel', 'sbin/launchd')}
        if init_receipt.get('stock_persona_init') or init_receipt.get('retained_apfs'):
            for name in ('sbin/launchd.ios', 'usr/libexec/usermanagerd',
                         'System/Library/Extensions/NativeAdrenoMetal.clients'):
                path = mount / name
                if path.resolve(strict=True) != path or not path.is_file():
                    raise ValueError(f'Expected the exact boot input: {name}')
                boot_support[name] = pin(path)['sha256']

    upstream = args.hfs_source.resolve()
    def run(*cmd):
        subprocess.run(cmd, check=True, timeout=180)
    git = ['git', '-C', str(upstream)]
    if (subprocess.check_output([*git, 'rev-parse', 'HEAD'], text=True).strip() != BASE['REVISION']
            or subprocess.check_output([*git, 'status', '--porcelain', '--untracked-files=no'])):
        raise ValueError('Pinned HFS source differs')
    build = out / 'hfs-tools'
    run('cmake', '-S', upstream, '-B', build, '-DCMAKE_POLICY_VERSION_MINIMUM=3.5',
        '-DCMAKE_C_FLAGS=-Wno-error=implicit-function-declaration')
    run('cmake', '--build', build, '--target', 'hfsplus', '--parallel', '4')

    source = out / 'replace-data-init.c'
    original = (GPU / 'apply-root-overlay.c').read_text()
    source.write_text(MOD['checked_replace'](original,
        'if (strcmp(name, "/System/Library/Extensions/NativeAdrenoMetal.clients") &&\n'
        '        strcmp(name, "/System/Library/xpc/launchd.plist"))',
        f'if (strcmp(name, "/{PID1}"))'))
    updater = out / 'replace-data-init'
    run('xcrun', 'clang', '-std=gnu17', '-Wall', '-Wextra', '-Werror', '-O2', '-I', upstream / 'includes',
        source, build / 'hfs/libhfs.a', build / 'common/libcommon.a', '-lz', '-o', updater)
    archive = out / 'empty.tar'
    with tarfile.open(archive, 'x'):
        pass
    target = out / 'ios26-root-persistent-data.hfsx'
    run('/bin/cp', '-c', previous, target)
    if previous.samefile(target) or target.stat().st_size != previous.stat().st_size:
        raise ValueError('Expected a distinct, equal-size local clone')
    target.chmod(0o600)
    run(updater, target, archive, '/' + PID1, payload)
    target.chmod(0o400)
    with MOUNTS['donor_image'](target, out / 'candidate-ro') as mount:
        candidate, mode = MOUNTS['require_path'](mount, PID1)
        st = candidate.stat()
        if (pin(candidate)['sha256'] != init['sha256'] or mode != previous_mode
                or (st.st_ino, st.st_uid, st.st_gid, st.st_nlink, st.st_flags) != prior_stat
                or any(pin(mount / name)['sha256'] != value for name, value in boot_support.items())):
            raise ValueError('Composed PID 1 or protected boot files differ')
        run('/usr/bin/codesign', '--verify', '--strict', candidate)
        volume_info = subprocess.check_output(['/usr/sbin/diskutil', 'info', '-plist', mount], timeout=20)
        (out / 'volume-info.plist').write_bytes(volume_info)
        run('/usr/sbin/diskutil', 'verifyVolume', mount)
    if pin(previous) != boot['candidate']:
        raise ValueError('Previous root changed')
    result = dict(passed=True, filesystem_verified=True, root_installed=False,
                  donor=boot['donor'], previous=boot['candidate'], candidate=pin(target),
                  init=init, boot_support=boot_support, hfs_source_revision=BASE['REVISION'])
    if init_receipt.get('retained_apfs'):
        result['retained_apfs_init'] = MOD['BUILD']['file_pin'](args.init.resolve())
    (out / 'compose-receipt.json').write_text(json.dumps(result, indent=2) + '\n')


if __name__ == '__main__':
    main()
