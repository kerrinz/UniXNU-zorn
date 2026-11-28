#!/usr/bin/env python3
"""Build the original Houji registrar with K80's scoped placeholder fallback."""

import argparse
import hashlib
import json
from pathlib import Path
import runpy
import shutil
import subprocess
import tarfile

HERE = Path(__file__).resolve().parent
PROJECT = HERE.parents[4]
GPU = HERE.parents[2] / 'gpu/ios26-screen-probe-foreground446'
MOUNTS = runpy.run_path(str(GPU / 'stage-root.py'))
HOUJI = '98bc0960f96076de8e8d16efcfb0c0603b166b85'
HFS = '7ac55ec64c96f7800d9818ce64c79670e7f02b67'
REGISTRAR = 'usr/libexec/houji-system-apps'


def pin(path):
    with path.open('rb') as stream:
        return dict(path=str(path), sha256=hashlib.file_digest(stream, 'sha256').hexdigest(),
                    bytes=path.stat().st_size)


def replace(source, before, after):
    if source.count(before) != 1:
        raise ValueError(f'Exact source anchor differs: {before}')
    return source.replace(before, after)


def verify_source(root, revision, paths):
    git = ['git', '-C', str(root)]
    if subprocess.check_output([*git, 'rev-parse', 'HEAD'], text=True).strip() != revision:
        raise ValueError(f'Exact source revision differs: {root}')
    if subprocess.check_output([*git, 'status', '--porcelain', '--', *paths]):
        raise ValueError(f'Unreviewed source changes: {root}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--persistent-root', type=Path, required=True)
    parser.add_argument('--hfs', type=Path, required=True)
    parser.add_argument('--hfs-build', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir()
    baseline = json.loads(args.persistent_root.read_text())
    root = Path(baseline['candidate']['path'])
    if pin(root) != baseline['candidate'] or root.stat().st_mode & 0o222:
        raise ValueError('Exact immutable persistent Data root required')

    upstream = PROJECT / 'UniXNU-houji'
    verify_source(upstream, HOUJI, ['tools/build-system-apps.py', 'userland/apps'])
    hfs = args.hfs.resolve(strict=True)
    verify_source(hfs, HFS, ['hfs', 'common', 'includes'])
    source = out / 'source'
    shutil.copytree(upstream / 'userland/apps', source / 'userland/apps')
    (source / 'tools').mkdir()
    build_script = source / 'tools/build-system-apps.py'
    shutil.copyfile(upstream / 'tools/build-system-apps.py', build_script)
    adapter = HERE / 'RegisterStockPlaceholder.inc'
    main_source = source / 'userland/apps/HoujiSystemApps.m'
    text = replace(main_source.read_text(), 'int main(void)', adapter.read_text() + '\n\nint main(void)')
    text = replace(text, '        for (NSString *name in [[expected allKeys] sortedArrayUsingSelector:@selector(compare:)]) {',
        '''#if HOUJI_SYSTEM_APPS_IOS26
        NSArray *priority = @[@"Calculator.app", @"Weather.app"];
        for (NSString *name in priority) {
            if (expected[name]) registerStockPlaceholder(workspace, proxyClass, lookup, name, expected[name]);
        }
        for (NSString *name in [[expected allKeys] sortedArrayUsingSelector:@selector(compare:)]) {
            if (![priority containsObject:name]) registerStockPlaceholder(workspace, proxyClass, lookup, name, expected[name]);
        }
#endif
        for (NSString *name in [[expected allKeys] sortedArrayUsingSelector:@selector(compare:)]) {''')
    main_source.write_text(text)

    unchanged = ('redwood/sbin/init', 'redwood/etc/var.skel', 'redwood/etc/rc',
                 'System/Library/LaunchDaemons/moe.houji.system-apps.plist',
                 'Applications/Calculator.app/Info.plist', 'Applications/Weather.app/Info.plist')
    registrar_build = out / 'registrar'
    with MOUNTS['donor_image'](root, out / 'prior-ro') as volume:
        current, mode = MOUNTS['require_path'](volume, REGISTRAR)
        st = current.stat()
        if mode != 0o755 or st.st_nlink != 1:
            raise ValueError('Wrong existing registrar metadata')
        original_program = pin(current)['sha256']
        preserved = {name: pin(volume / name)['sha256'] for name in unchanged}
        subprocess.run(['/usr/bin/env', 'python3', build_script, '--profile', 'ios26',
                        '--system-root', volume, '--output', registrar_build], check=True, timeout=120)

    tool_source = out / 'replace-app-registrar.c'
    tool_source.write_text(replace((GPU / 'apply-root-overlay.c').read_text(),
        'if (strcmp(name, "/System/Library/Extensions/NativeAdrenoMetal.clients") &&\n'
        '        strcmp(name, "/System/Library/xpc/launchd.plist"))',
        f'if (strcmp(name, "/{REGISTRAR}"))'))
    tool = out / 'replace-app-registrar'
    build = args.hfs_build.resolve(strict=True)
    subprocess.run(['xcrun', 'clang', '-std=gnu17', '-Wall', '-Wextra', '-Werror', '-O2',
                    '-I', hfs/'includes', tool_source, build/'hfs/libhfs.a', build/'common/libcommon.a',
                    '-lz', '-o', tool], check=True)
    archive = out / 'empty.tar'
    with tarfile.open(archive, 'x'):
        pass
    target = out / 'ios26-root-app-registrar.hfsx'
    subprocess.run(['/bin/cp', '-c', root, target], check=True)
    if target.samefile(root) or target.stat().st_size != root.stat().st_size:
        raise ValueError('Expected an independent offline root clone')
    target.chmod(0o600)
    program = registrar_build / 'houji-system-apps'
    subprocess.run([tool, target, archive, '/' + REGISTRAR, program], check=True)
    target.chmod(0o400)
    with MOUNTS['donor_image'](target, out / 'candidate-ro') as volume:
        current, mode = MOUNTS['require_path'](volume, REGISTRAR)
        after = current.stat()
        if (mode != 0o755 or (st.st_ino, st.st_nlink, st.st_flags) !=
                (after.st_ino, after.st_nlink, after.st_flags)
                or pin(current)['sha256'] != pin(program)['sha256']
                or any(pin(volume / name)['sha256'] != digest for name, digest in preserved.items())):
            raise ValueError('Registrar or protected root input differs')
        subprocess.run(['/usr/bin/codesign', '--verify', '--strict', current], check=True)
        subprocess.run(['/usr/sbin/diskutil', 'verifyVolume', volume], check=True, timeout=120)
    if pin(root) != baseline['candidate']:
        raise ValueError('Source root changed')
    record = dict(passed=True, filesystem_verified=True, root_installed=False,
                  donor=baseline['donor'], previous=baseline['candidate'], candidate=pin(target),
                  houji_revision=HOUJI, original_registrar_sha256=original_program,
                  registrar=pin(program), build=pin(registrar_build/'build-result.json'),
                  adapter=pin(adapter), preserved=preserved)
    (out / 'compose-receipt.json').write_text(json.dumps(record, indent=2)+'\n')


if __name__ == '__main__':
    main()
