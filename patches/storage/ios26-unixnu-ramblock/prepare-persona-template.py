#!/usr/bin/env python3
"""Pin an exact empty houji persona seed for one guarded native-init comparison."""
import argparse
import hashlib
import json
from pathlib import Path
import plistlib
import runpy
import subprocess

HERE = Path(__file__).resolve().parent
PATH = '/private/var/keybags/persona.kb'
BACKUP = '/private/var/keybags/.k80-persona-empty-v1'
EMPTY_SHA256 = '68a5d13f0e3ac61e8e8451ff048b2aee03b0cfabd8ad40f345ef8f175e0c286f'
REVISION = '98bc0960f96076de8e8d16efcfb0c0603b166b85'
SOURCE = 'tools/build-ios26-userland.py'
HFS_REVISION = '7ac55ec64c96f7800d9818ce64c79670e7f02b67'
# This root's PID 1 mounts retained Data but does not run usermanagerd --init.
# The comparison must precede the stock launchd task, not an earlier initializer.
ROOT_OVERLAY_SHA256 = '819b750a3b249b116723b4afef744905ab4d9bd50cb925296407324dd4ff0e36'


def empty_bytes():
    raw = plistlib.dumps({'UsePersonaManifestVersion': 1, 'UsePersonaGenerationID': 1,
                         'UserPersonaDictionary': {}}, fmt=plistlib.FMT_BINARY)
    if hashlib.sha256(raw).hexdigest() != EMPTY_SHA256:
        raise ValueError('The pinned empty-template serialization changed')
    return raw


def header(record):
    raw = bytes.fromhex(record['before_hex'])
    if (raw != empty_bytes() or record['path'] != PATH or record['backup'] != BACKUP
            or record['before_sha256'] != EMPTY_SHA256):
        raise ValueError('Only the exact empty houji template and fixed backup are admitted')
    return ('static const unsigned char zorn26PersonaEmpty[] = {' +
            ','.join(map(str, raw)) + '};\n')


def inspect(image, hfs, out, pin):
    """Use the existing open-source reader with a read-only fd and denied writes."""
    git = ['git', '-C', str(hfs)]
    if (subprocess.check_output([*git, 'rev-parse', 'HEAD'], text=True).strip() != HFS_REVISION
            or subprocess.check_output([*git, 'status', '--porcelain', '--',
                                        'hfs', 'common', 'includes', 'CMakeLists.txt'])):
        raise ValueError('Expected the pinned clean HFS reader source')
    build = out/'hfs-build'
    commands = [['cmake', '-S', str(hfs), '-B', str(build), '-DCMAKE_POLICY_VERSION_MINIMUM=3.5',
                 '-DCMAKE_C_FLAGS=-Wno-error=implicit-function-declaration'],
                ['cmake', '--build', str(build), '--target', 'hfs', '--parallel', '4']]
    source, tool = HERE/'inspect-persona-template.c', out/'inspect-persona-template'
    policy = dict(path=PATH, backup=BACKUP, before_hex=empty_bytes().hex(), before_sha256=EMPTY_SHA256)
    generated = out/'ZornStockPersonaTemplateInput26.h'
    generated.write_text(header(policy))
    commands += [['xcrun', 'clang', '-std=gnu17', '-Wall', '-Wextra', '-Werror', '-O2',
                  '-I', str(hfs/'includes'), '-I', str(out), str(source),
                  str(build/'hfs/libhfs.a'), str(build/'common/libcommon.a'), '-lz', '-o', str(tool)]]
    (out/'build-commands.json').write_text(json.dumps(commands, indent=2)+'\n')
    with (out/'build.log').open('x') as log:
        for command in commands:
            subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=180)
    raw = subprocess.check_output([str(tool), str(image)], text=True, timeout=60)
    metadata = json.loads(raw)
    return dict(metadata=metadata, source=pin(source), tool=pin(tool), generated=pin(generated),
                hfs_revision=HFS_REVISION, hfs_archives=[pin(build/name) for name in ('hfs/libhfs.a','common/libcommon.a')])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--snapshot', type=Path, required=True)
    parser.add_argument('--hfs-source', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    api = runpy.run_path(str(HERE.with_name('ios26-stock-app-view')/'inspect-data.py'))
    upstream = HERE.parents[3]/'UniXNU-houji'
    source = upstream/SOURCE
    committed = subprocess.check_output(['git', '-C', str(upstream), 'show', REVISION+':'+SOURCE], timeout=20)
    if source.read_bytes() != committed:
        raise ValueError('The empty template source differs from its pinned commit')
    proof = json.loads(args.snapshot.read_text())
    image = args.snapshot.resolve().with_name('journal-replay.hfsx')
    if (not proof['journal_replay_on_local_clone'] or not proof['read_only_mount']
            or api['PIN'](image)['sha256'] != proof['inspected_image_sha256']):
        raise ValueError('Expected the verified local Data snapshot')
    out = args.out.resolve()
    out.mkdir()
    inspection = inspect(image, args.hfs_source.resolve(), out, api['PIN'])
    if api['PIN'](image)['sha256'] != proof['inspected_image_sha256']:
        raise ValueError('The inspected local snapshot changed')
    record = dict(snapshot=api['PIN'](args.snapshot.resolve()), run=proof['run'],
                  path=PATH, backup=BACKUP, before_hex=empty_bytes().hex(), before_sha256=EMPTY_SHA256,
                  inspection=inspection, observed_inode=inspection['metadata']['inode'],
                  runtime_identity_gates=['same HFS mount', 'single link', 'root:root', '0600', 'same inode after rename'],
                  reference_repository='https://github.com/lonzzi/UniXNU-houji',
                  reference_revision=REVISION, reference_path=SOURCE,
                  reference_source=api['PIN'](source), root_overlay_sha256=ROOT_OVERLAY_SHA256,
                  operation='RENAME_EXCL; preserve bytes, inode, ownership and mode',
                  initialization='Unmodified stock launchd tasks; no manufactured persona',
                  independent_recovery_watchdog_retained=True, default_release=False)
    header(record)
    (out/'policy.json').write_text(json.dumps(record, indent=2)+'\n')
    print(out/'policy.json')


if __name__ == '__main__':
    main()
