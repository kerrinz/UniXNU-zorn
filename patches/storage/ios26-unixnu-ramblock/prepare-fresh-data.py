#!/usr/bin/env python3
"""Provision a new local Data seed from the selected root's initial template, never a live Data image."""
import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import plistlib
import runpy
import stat
import subprocess

HERE = Path(__file__).resolve().parent
DATA = runpy.run_path(str(HERE / 'data-size.py'))
ROOT = HERE.parents[3]
PACKED = ROOT/'UniXNU/drivers/DarwinBoot/Test/packed_ramdisk.py'
MOUNT = runpy.run_path(str(HERE.with_name('ios26-stock-app-view')/'inspect-data.py'))['MOUNT']
EMPTY_SHA = '3fc25a8df5a044c3cac30b594a61b448c812d329ca3ff2c6c6634612f1edceb4'
HFS_REV = '7ac55ec64c96f7800d9818ce64c79670e7f02b67'
BUDDY_PREF = '/mobile/Library/Preferences/com.apple.purplebuddy.plist'
BUDDY_TEMPLATE_SHA = 'd0032a8e59d514db512af96221fca503706341efeae23b1349f4c4b6f4a9a76a'


def official_buddy_template(original):
    # UniXNU 627c932a1573, scripts/seed-data-skip-setup.py, purplebuddy domain.
    # Replace only the known fresh houji template, never a user's preferences.
    if hashlib.sha256(original).hexdigest() != BUDDY_TEMPLATE_SHA:
        raise ValueError('Unexpected first-boot PurpleBuddy template')
    return plistlib.dumps(dict(SetupDone=True, SetupFinishedAllSteps=True,
                               SetupVersion=11, daemonizeNeedsToRun=False), fmt=plistlib.FMT_BINARY)


def pin(path):
    path = path.resolve(strict=True)
    with path.open('rb') as stream:
        sha = hashlib.file_digest(stream, 'sha256').hexdigest()
    return dict(path=str(path), sha256=sha, bytes=path.stat().st_size)


def relative(path):
    p = PurePosixPath(path)
    if str(p) != path or '..' in p.parts or not p.is_relative_to('/private/var'):
        raise ValueError('Data template destination escaped /private/var')
    return '/' + str(p.relative_to('/private/var')).removeprefix('.')


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('root-composition', 'empty-seed', 'hfs-source', 'hfs-build', 'out'):
        p.add_argument('--'+name, type=Path, required=True)
    p.add_argument('--official-buddy-control', action='store_true',
                   help='use the four UniXNU PurpleBuddy fields in an independent fresh seed')
    p.add_argument('--empty-seed-sha256', help='required independent pin for the new non-default empty HFSX template')
    DATA['add_data_size'](p)
    a = p.parse_args()
    DATA['validate_size'](p, a)
    out = a.out.resolve(); out.mkdir()
    composition = json.loads(a.root_composition.read_text())
    image = Path(composition['candidate']['path'])
    if not composition['passed'] or not composition['filesystem_verified'] or pin(image) != composition['candidate']:
        raise ValueError('Expected verified root composition')
    expected = EMPTY_SHA if a.data_size_gib == 4 else a.empty_seed_sha256
    if not expected or pin(a.empty_seed)['sha256'] != expected or a.empty_seed_sha256 not in (None, expected):
        raise ValueError('Expected the pinned empty HFSX seed for this Data size')
    revision = subprocess.check_output(['git', '-C', a.hfs_source, 'rev-parse', 'HEAD'], text=True).strip()
    if revision != HFS_REV or subprocess.check_output(['git', '-C', a.hfs_source, 'diff', 'HEAD', '--', 'hfs', 'includes', 'common']):
        raise ValueError('Public HFS source differs')
    api = runpy.run_path(str(PACKED))
    logical, regions = api['regions'](a.empty_seed.read_bytes())
    if logical != a.data_size_gib << 30:
        raise ValueError('Empty HFSX seed size differs from requested Data size')
    seed_image = out/'fresh-data.hfsx'
    with seed_image.open('xb') as stream:
        stream.truncate(logical)
        for offset, data in regions: stream.seek(offset); stream.write(data)
    seed_image.chmod(0o600)
    rows = {}
    files = out/'files'; files.mkdir()
    def entry(kind, mode, uid, gid, path, data=None, origin=None):
        if path in rows: raise ValueError('Duplicate Data destination: '+path)
        record = dict(type=kind, mode=mode, uid=uid, gid=gid, path=path, origin=origin)
        value = '-'
        if kind == 'f':
            source = files/str(len(rows)); source.write_bytes(data)
            record['source'] = pin(source); value = str(source)
        elif kind == 'l': value = data; record['target'] = data
        record['value'] = value; rows[path] = record
    with MOUNT(image, out/'root-readonly', owners=False) as volume:
        template = (volume/'redwood/etc/var.skel').read_bytes()
        (out/'var.skel').write_bytes(template)
        for line in template.decode().splitlines():
            if not line or line.startswith('#'): continue
            f = line.split('\t')
            if f[0] in ('d', 'f'):
                path = relative(f[4])
                if path == '/keybags/persona.kb': continue
                source = None
                if f[0] == 'f':
                    src = volume/('redwood'+f[5])
                    if src.resolve() != src or not stat.S_ISREG(src.lstat().st_mode):
                        raise ValueError('Expected ordinary template source: '+str(src))
                    source = src.read_bytes()
                    if a.official_buddy_control and path == BUDDY_PREF:
                        source = official_buddy_template(source)
                entry(f[0], int(f[1], 8), int(f[2]), int(f[3]), path, source, f[5] if f[0]=='f' else 'var.skel')
            elif f[0] == 'l': entry('l', 0o777, 0, 0, relative(f[2]), f[1], 'var.skel')
            else: raise ValueError('Unknown template entry')
    origin = json.loads((HERE/'session-directories.json').read_text())
    for path in origin['selected_missing_directories'] + ['keybags/backup', 'PersonaVolumes', 'containers/Shared/SystemGroup']:
        parts = PurePosixPath('/'+path).parts
        for n in range(2, len(parts)+1):
            path = str(PurePosixPath(*parts[:n]))
            if path not in rows: entry('d', 0o755, 0, 0, path, origin='official session directory fixture')
    # The runtime repair list above describes an already populated Data volume.
    # A fresh seed also needs these upstream fixture directories. Use the
    # numeric metadata observed on 23G90, including the sticky mobile tmp.
    for path, mode, uid, gid in (
            ('/containers/Data/System', 0o755, 0, 0),
            ('/mobile/Containers', 0o755, 0, 501),
            ('/mobile/Documents', 0o755, 501, 501),
            ('/mobile/tmp', 0o1777, 501, 501),
            # UniXNU's skip-setup fixture creates the global Bundle parent.
            # 23G90 containermanagerd assigns global bundles to _installd.
            ('/containers/Bundle', 0o755, 33, 33)):
        if path not in rows:
            entry('d', mode, uid, gid, path, origin='fresh 23G90 container and user directories')
        elif rows[path]['type'] != 'd':
            raise ValueError('Expected a Data directory in the root template: ' + path)
    for path in ('/db/diagnostics/.migrated', '/db/diagnostics/timesync/.migrated', '/db/uuidtext/.migrated'):
        entry('f', 0o644, 272, 272, path, b'', 'existing PID 1 template initialization')
    entry('f', 0o644, 0, 0, '/db/com.apple.xpc.launchd/disabled.plist',
          plistlib.dumps({'com.apple.watchdogd': True}), 'official BootWatchdogPolicy: unavailable native backend only')
    entry('f', 0o644, 0, 0, '/db/com.apple.xpc.launchd/disabled.migrated', b'', 'official BootWatchdogPolicy')
    entry('f', 0o600, 0, 0, '/.zorn26-template-v1', b'K80 23G90 Data v1\n', 'offline completion of initial Data template')
    records = sorted(rows.values(), key=lambda r: (r['type'] != 'd', r['path'].count('/'), r['path']))
    manifest = ''.join(f"{r['type']}\t{r['mode']:o}\t{r['uid']}\t{r['gid']}\t{r['path']}\t{r['value']}\n" for r in records)
    (out/'manifest.tsv').write_text(manifest)
    archives = [a.hfs_build/'hfs/libhfs.a', a.hfs_build/'common/libcommon.a']
    command = ['clang', '-Wall', '-Wextra', '-Werror', '-I'+str(a.hfs_source/'includes'), str(HERE/'provision-fresh-data.c'),
               *map(str, archives), '-lz', '-o', str(out/'provision-fresh-data')]
    subprocess.run(command, check=True)
    for action in ('apply', 'verify'):
        result = subprocess.run([out/'provision-fresh-data', seed_image, action], input=manifest, text=True,
                                capture_output=True)
        (out/(action+'.log')).write_text(result.stdout+result.stderr); result.check_returncode()
    with MOUNT(seed_image, out/'data-readonly', owners=False) as volume:
        for r in records:
            node = volume/r['path'].lstrip('/')
            st = node.lstat()
            if r['type'] == 'f':
                if not stat.S_ISREG(st.st_mode) or pin(node)['sha256'] != r['source']['sha256']:
                    raise ValueError('Native filesystem readback differs: '+r['path'])
            elif r['type'] == 'd':
                if not stat.S_ISDIR(st.st_mode): raise ValueError('Directory missing: '+r['path'])
            elif not stat.S_ISLNK(st.st_mode) or str(node.readlink()) != r['target']:
                raise ValueError('Symlink differs: '+r['path'])
        # verifyVolume may remount at the volume's default path, so do this last.
        with (out/'fsck.log').open('w') as log:
            subprocess.run(['/usr/sbin/diskutil', 'verifyVolume', volume], stdout=log,
                           stderr=subprocess.STDOUT, check=True, timeout=120)
    packed = out/'fresh-data.dbr'; info = api['pack'](seed_image, packed)
    description, seed_header = api['inspect'](packed)
    header_tool = out/'encode-header'
    subprocess.run(['clang++', '-std=c++17', '-I'+str(ROOT/'UniXNU/drivers/RamBlock'),
                    HERE/'encode-data-header.cpp', '-o', header_tool], check=True)
    DATA['validate_seed'](description, a.data_size_gib, seed_header)
    header = subprocess.check_output([header_tool, description['sha256'], str(a.data_size_gib)])
    if a.data_size_gib == 4:
        runpy.run_path(str(HERE/'persistent-data-recovery.py'))['verify_header'](header, description['sha256'])
    elif int.from_bytes(header[16:24], 'little') != logical // 4096 or header[24:56].hex() != description['sha256']:
        raise ValueError('Fresh Data header size or identity differs')
    (out/'fresh-data-header.bin').write_bytes(header)
    setup = rows[BUDDY_PREF]
    setup_state = plistlib.loads(Path(setup['source']['path']).read_bytes())
    if any(setup_state.get(key) is not True for key in ('SetupDone', 'SetupFinishedAllSteps')):
        raise ValueError('skipsetup was not retained')
    report = dict(verified=True, fresh_data=True, prior_persona_records_copied=False, skipsetup=True,
                  source_composition=pin(a.root_composition), root=composition['candidate'], original_seed=pin(a.empty_seed),
                  seed=pin(packed), seed_identity=description['sha256'], header=pin(out/'fresh-data-header.bin'),
                  manifest=pin(out/'manifest.tsv'), entries=records, hfs_revision=revision,
                  tools=[pin(HERE/'provision-fresh-data.c'),pin(HERE/'prepare-fresh-data.py'),pin(PACKED),*map(pin,archives)],
                  command=command, packed=info, data_size_gib=a.data_size_gib, logical_bytes=logical, phone_access=False,
                  watchdog_reference=dict(repository='https://github.com/UniXNU/UniXNU-sheng',
                    revision='6a3d35c02504b712897799c5481952a61761325d', path='package/BootWatchdogPolicy.c',
                    sha256='243ba6430c6a095fa986bc01d6237ef5811d71ca40a122cacf6421a0289aac31'),
                  independent_recovery_watchdog_seconds=300)
    if a.official_buddy_control:
        report['buddy_preference_control'] = dict(path=BUDDY_PREF, original_sha256=BUDDY_TEMPLATE_SHA,
                candidate_sha256=setup['source']['sha256'], reference_revision='627c932a1573483dd44c29b48a113c3761dd8f55',
                reference_file='scripts/seed-data-skip-setup.py', fields=setup_state)
    (out/'fresh-data.json').write_text(json.dumps(report, indent=2)+'\n')
    print(out/'fresh-data.json')


if __name__ == '__main__': main()
