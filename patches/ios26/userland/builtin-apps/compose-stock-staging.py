#!/usr/bin/env python3
"""Add Apple's stock application staging input to an independent K80 root candidate."""

import argparse
import json
from pathlib import Path
import plistlib
import runpy
import subprocess
import tarfile

HERE = Path(__file__).resolve().parent
CONTROL = runpy.run_path(str(HERE/'compose-placeholder-control.py'))
REGISTRAR = runpy.run_path(str(HERE/'compose-registrar.py'))
MOUNT = CONTROL['MOUNTS']['donor_image']
pin = CONTROL['pin']
RC = 'redwood/etc/rc'
TEMPLATE = 'redwood/etc/var.skel'
PID1 = 'redwood/sbin/init'
HELPER = 'redwood/sbin/zorn-stage-stock-apps'
OBSERVER = 'usr/libexec/zorn-app-check'
LABEL = 'org.unixnu.zorn.stock-migration'
JOB = f'System/Library/LaunchDaemons/{LABEL}.plist'
CACHE = 'System/Library/xpc/launchd.plist'
IX_JOB = 'System/Library/LaunchDaemons/com.apple.installcoordinationd.plist'
IX_PROGRAM = '/System/Library/PrivateFrameworks/InstallCoordination.framework/Support/installcoordinationd'
IX_STDERR = '/private/var/db/zorn-installcoordination.log'
STOCK_ARCHIVE = 'redwood/stock-staging-payloads'
COMMAND = b'/redwood/sbin/zorn-stage-stock-apps >> /private/var/db/zorn-stock-app-staging.log\n'


def run(*command):
    subprocess.run(command, check=True, timeout=120)


def first_boot_template(volume, original):
    names = ('com.apple.migration.plist', 'com.apple.DataMigration.plist',
             'ByHost/com.apple.migration..plist', 'ByHost/com.apple.migration.plist',
             'ByHost/com.apple.DataMigration..plist', 'ByHost/com.apple.DataMigration.plist')
    expected = {f'/private/var/{user}/Library/Preferences/{name}'
                for user in ('mobile', 'root') for name in names}
    removed = {}
    retained = []
    for line in original.splitlines(keepends=True):
        fields = line.decode().rstrip('\n').split('\t')
        if len(fields) < 5 or fields[4] not in expected:
            retained.append(line)
            continue
        destination = fields[4]
        source = '/var/' + destination.removeprefix('/private/var/')
        if len(fields) != 6 or fields[0] != 'f' or fields[5] != source or destination in removed:
            raise ValueError('Unexpected first-boot migration template entry: ' + destination)
        source_path, _ = CONTROL['MOUNTS']['require_path'](volume, 'redwood' + source)
        if plistlib.loads(source_path.read_bytes()).get('LastSystemVersion') != '23G90':
            raise ValueError('Unexpected first-boot migration preference: ' + destination)
        removed[destination] = pin(source_path)['sha256']
    if set(removed) != expected:
        raise ValueError('First-boot migration control requires all twelve seeded preferences')
    return b''.join(retained), removed


def omit_empty_persona_template(volume, template):
    path = '/var/keybags/persona.kb'
    entry = f'f\t600\t0\t0\t/private{path}\t{path}\n'.encode()
    rows = template.splitlines(keepends=True)
    destination = ('/private' + path).encode()
    matches = [row for row in rows if row.rstrip(b'\r\n').split(b'\t')[4:5] == [destination]]
    if matches != [entry]:
        raise ValueError('Expected exactly the houji persona template entry')
    source, _ = CONTROL['MOUNTS']['require_path'](volume, 'redwood' + path)
    digest = pin(source)['sha256']
    if digest != '68a5d13f0e3ac61e8e8451ff048b2aee03b0cfabd8ad40f345ef8f175e0c286f':
        raise ValueError('Refuse to omit an unrecognized persona manifest')
    return b''.join(row for row in rows if row != entry), digest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--persistent-root', type=Path, required=True)
    parser.add_argument('--hfs', type=Path, required=True)
    parser.add_argument('--hfs-build', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--first-boot-migration-template', action='store_true',
                        help='omit seeded completion preferences for a pristine Data control')
    parser.add_argument('--isolated-pid1', type=Path, help='isolated migration PID 1 build receipt')
    parser.add_argument('--stock-in-inbox-only', action='store_true',
                        help='hide the two complete bundles from the system application scan')
    parser.add_argument('--omit-empty-persona-template', action='store_true',
                        help='leave the generated empty persona manifest out of a fresh RAM Data template')
    parser.add_argument('--populated-observer', action='store_true',
                        help='include the read-only registration sampler for a populated RAM overlay')
    parser.add_argument('--coordinator-log', action='store_true',
                        help='capture the native installation coordinator stderr on the volatile Data overlay')
    parser.add_argument('--migration-stderr', action='store_true',
                        help='enable original OS activity stderr before stock launchd for volatile diagnostics')
    args = parser.parse_args()
    if args.migration_stderr and not args.populated_observer:
        parser.error('--migration-stderr requires the volatile observer')
    if args.coordinator_log and not args.populated_observer:
        parser.error('--coordinator-log requires --populated-observer')
    if args.populated_observer and (args.isolated_pid1 or args.first_boot_migration_template):
        parser.error('The populated observer needs the normal persistent PID 1 and Data template')
    out = args.out.resolve()
    out.mkdir()
    stock = json.loads(args.persistent_root.read_text())
    isolated = args.isolated_pid1 is not None
    observe = isolated or args.populated_observer
    if args.omit_empty_persona_template and not isolated:
        raise ValueError('The empty persona manifest comparison requires isolated RAM Data')
    if isolated and not args.first_boot_migration_template:
        raise ValueError('Isolated migration root requires the first-boot template')
    if args.stock_in_inbox_only and not isolated:
        raise ValueError('The stock layout control requires isolated Data')
    root = Path(stock['candidate']['path'])
    if pin(root) != stock['candidate'] or root.stat().st_mode & 0o222:
        raise ValueError('Expected exact immutable persistent Data root')
    if isolated:
        init = json.loads(args.isolated_pid1.read_text())
        pid1 = Path(init['init']['path'])
        if not init['isolated_migration'] or pin(pid1)['sha256'] != init['init']['sha256']:
            raise ValueError('Exact isolated PID 1 required')
        if args.omit_empty_persona_template and not init.get('stock_persona_init'):
            raise ValueError('The empty persona manifest comparison requires the stock initializer')
        run('/usr/bin/codesign', '--verify', '--strict', pid1)

    helper = out / Path(HELPER).name
    src = HERE/'StageStockApps.c'
    sdk = subprocess.check_output(['xcrun', '--sdk', 'iphoneos', '--show-sdk-path'], text=True).strip()
    compile_command = ['xcrun', '--sdk', 'iphoneos', 'clang', '-target', 'arm64e-apple-ios26.0',
        '-isysroot', sdk, '-std=c17', '-D_DARWIN_C_SOURCE', '-Wall', '-Wextra', '-Werror', '-O2',
        '-fstack-protector-strong', str(src), '-o', str(helper)]
    if isolated:
        compile_command.insert(-3, '-DZORN_ISOLATED_MIGRATION_DATA=1')
    if args.stock_in_inbox_only:
        compile_command.insert(-3, '-DZORN_STOCK_PAYLOAD_IN_REDWOOD=1')
    if args.coordinator_log:
        compile_command.insert(-3, '-DZORN_COORDINATOR_STDERR=1')
    run(*compile_command)
    run('/usr/bin/codesign', '--force', '--sign', '-', '--timestamp=none', helper)
    run('/usr/bin/codesign', '--verify', '--strict', helper)
    preserved_paths = ('usr/libexec/houji-system-apps',
        'sbin/launchd.ios', 'System/Library/LaunchDaemons/moe.houji.system-apps.plist')
    if not isolated:
        preserved_paths += (PID1,)
    if not args.first_boot_migration_template:
        preserved_paths += (TEMPLATE,)
    migration_control = None
    observer_receipt = None
    original_cache = None
    coordinator_log = None
    with MOUNT(root, out/'source-ro') as volume:
        apps = CONTROL['inspect'](volume, CONTROL['PLACEHOLDERS'])
        if args.stock_in_inbox_only and ((volume/STOCK_ARCHIVE).exists() or (volume/STOCK_ARCHIVE).is_symlink()):
            raise ValueError('The stock staging source archive already exists')
        rc, mode = CONTROL['MOUNTS']['require_path'](volume, RC)
        original = rc.read_bytes()
        if (original.count(b'exec /sbin/launchd.ios\n') != 1 or COMMAND in original
                or (volume/HELPER).exists() or (volume/HELPER).is_symlink()):
            raise ValueError('Unexpected existing staging or PID 1 launch order')
        rc_stat = rc.stat()
        preserved = {name: pin(volume/name)['sha256'] for name in preserved_paths}
        if isolated:
            old_pid1, pid1_mode = CONTROL['MOUNTS']['require_path'](volume, PID1)
            pid1_stat = old_pid1.stat()
            if pin(old_pid1)['sha256'] != stock['init']['sha256']:
                raise ValueError('Persistent root PID 1 changed')
        if observe:
            for path in (JOB, OBSERVER):
                if (volume/path).exists() or (volume/path).is_symlink():
                    raise ValueError('Existing stock migration job or observer')
            cache = volume/CACHE
            if cache.exists() or cache.is_symlink():
                cache, cache_mode = CONTROL['MOUNTS']['require_path'](volume, CACHE)
                cache_stat = cache.stat()
                original_cache = plistlib.loads(cache.read_bytes())
                jobs = original_cache['LaunchDaemons']
                if '/' + JOB in jobs or any(x.get('Label') == LABEL for x in jobs.values() if isinstance(x, dict)):
                    raise ValueError('Existing stock migration job label')
        if args.coordinator_log:
            if original_cache is not None:
                raise ValueError('Expected the validated standalone launchd job layout')
            path, ix_mode = CONTROL['MOUNTS']['require_path'](volume, IX_JOB)
            ix_stat = path.stat()
            original_job = plistlib.loads(path.read_bytes())
            if (original_job.get('Label') != 'com.apple.installcoordinationd'
                    or original_job.get('ProgramArguments') != [IX_PROGRAM]
                    or original_job.get('UserName') != 'mobile'
                    or original_job.get('StandardErrorPath') != '/dev/null'
                    or original_job.get('EnvironmentVariables')):
                raise ValueError('Unexpected installation coordinator job')
            ix_job = dict(original_job, StandardErrorPath=IX_STDERR,
                          EnvironmentVariables={'ACTIVITY_LOG_STDERR': 'YES'})
            ix_file = out/Path(IX_JOB).name
            ix_file.write_bytes(plistlib.dumps(ix_job, fmt=plistlib.FMT_BINARY, sort_keys=False))
            preserved[IX_PROGRAM.lstrip('/')] = pin(volume/IX_PROGRAM.lstrip('/'))['sha256']
            coordinator_log = dict(original_sha256=pin(path)['sha256'], replacement=pin(ix_file),
                                   path=IX_STDERR)
        if args.first_boot_migration_template:
            template, template_mode = CONTROL['MOUNTS']['require_path'](volume, TEMPLATE)
            template_stat = template.stat()
            updated_template, omitted = first_boot_template(volume, template.read_bytes())
            migration_control = dict(omitted_preferences=omitted, original_sha256=pin(template)['sha256'],
                                     requires_pristine_data=True)
            if args.omit_empty_persona_template:
                updated_template, digest = omit_empty_persona_template(volume, updated_template)
                migration_control['omitted_generated_persona_sha256'] = digest

    if observe:
        observer = out/Path(OBSERVER).name
        observer_source = HERE/'InspectBuiltinApps.mm'
        observer_compile = ['xcrun', '--sdk', 'iphoneos', 'clang++', '-target', 'arm64e-apple-ios26.0',
            '-isysroot', sdk, '-std=c++17', '-DZORN_STOCK_MIGRATION_OBSERVER', '-fobjc-arc',
            '-Wall', '-Wextra', '-Werror', '-O2', '-framework', 'Foundation',
            str(observer_source), '-o', str(observer)]
        if args.populated_observer:
            observer_compile.insert(observer_compile.index('-fobjc-arc'), '-DZORN_POPULATED_MIGRATION_OBSERVER')
        run(*observer_compile)
        run('/usr/bin/codesign', '--force', '--sign', '-', '--timestamp=none', observer)
        run('/usr/bin/codesign', '--verify', '--strict', observer)
        job = dict(Label=LABEL, UserName='mobile', RunAtLoad=True, ProcessType='Background',
                   ProgramArguments=['/'+OBSERVER, '--migration-report',
                                     apps['Calculator.app']['actual'], apps['Weather.app']['actual']])
        job_file = out/Path(JOB).name
        job_file.write_bytes(plistlib.dumps(job))
        if original_cache is not None:
            cache_file = out/Path(CACHE).name
            new_cache = {**original_cache, 'LaunchDaemons': {**jobs, '/'+JOB: job}}
            cache_file.write_bytes(plistlib.dumps(new_cache, fmt=plistlib.FMT_BINARY, sort_keys=False))
        observer_receipt = dict(program=pin(observer), source=pin(observer_source),
                                implementation=pin(HERE/'StockMigrationProbe.inc'), wire=pin(HERE/'ZornStockMigrationWire.h'),
                                job=pin(job_file), launchd_cache_present=original_cache is not None,
                                compile=observer_compile)

    archive = out/'helper.tar'
    with tarfile.open(archive, 'x', format=tarfile.USTAR_FORMAT) as tar:
        if args.stock_in_inbox_only:
            folder = tarfile.TarInfo(STOCK_ARCHIVE)
            folder.type, folder.mode = tarfile.DIRTYPE, 0o755
            tar.addfile(folder)
        added = [(HELPER, helper, 0o755)]
        if observe:
            added.extend([(OBSERVER, observer, 0o755), (JOB, job_file, 0o644)])
        for name, source_file, file_mode in added:
            member = tarfile.TarInfo(name)
            member.mode, member.size = file_mode, source_file.stat().st_size
            with source_file.open('rb') as payload:
                tar.addfile(member, payload)
    rc_update = out/'rc'
    rc_update.write_bytes(COMMAND + (b'export ACTIVITY_LOG_STDERR=YES\n' if args.migration_stderr else b'') + original)

    hfs = args.hfs.resolve(strict=True)
    build = args.hfs_build.resolve(strict=True)
    REGISTRAR['verify_source'](hfs, REGISTRAR['HFS'], ['hfs', 'common', 'includes'])
    source = out/'apply-staging.c'
    paths = [RC]
    if coordinator_log:
        paths.append(IX_JOB)
    if migration_control:
        paths.append(TEMPLATE)
    if isolated:
        paths.append(PID1)
    if observe and original_cache is not None:
        paths.append(CACHE)
    permitted = ' && '.join(f'strcmp(name, "/{path}")' for path in paths)
    source.write_text(REGISTRAR['replace']((CONTROL['GPU']/'apply-root-overlay.c').read_text(),
        'if (strcmp(name, "/System/Library/Extensions/NativeAdrenoMetal.clients") &&\n'
        '        strcmp(name, "/System/Library/xpc/launchd.plist"))', f'if ({permitted})'))
    updater = out/'apply-staging'
    run('xcrun', 'clang', '-std=gnu17', '-Wall', '-Wextra', '-Werror', '-O2', '-I', hfs/'includes',
        source, build/'hfs/libhfs.a', build/'common/libcommon.a', '-lz', '-o', updater)
    target = out/'ios26-root-stock-staging.hfsx'
    run('/bin/cp', '-c', root, target)
    if target.samefile(root) or target.stat().st_size != root.stat().st_size:
        raise ValueError('Expected independent offline clone')
    target.chmod(0o600)
    run(updater, target, archive, '/'+RC, rc_update)
    if coordinator_log:
        ix_empty = out/'empty-ix.tar'
        ix_empty.touch(exist_ok=False)
        run(updater, target, ix_empty, '/'+IX_JOB, ix_file)
    if migration_control:
        replacement = out/'var.skel'
        replacement.write_bytes(updated_template)
        empty = out/'empty.tar'
        empty.touch(exist_ok=False)
        run(updater, target, empty, '/'+TEMPLATE, replacement)
        migration_control['updated_sha256'] = pin(replacement)['sha256']
        if isolated:
            run(updater, target, empty, '/'+PID1, pid1)
    if observe and original_cache is not None:
        empty = out/'empty-cache.tar'
        empty.touch(exist_ok=False)
        run(updater, target, empty, '/'+CACHE, cache_file)
    if args.stock_in_inbox_only:
        with CONTROL['writable_clone'](target, out/'stock-layout-rw') as volume:
            for name in apps:
                old, destination = volume/'Applications'/name, volume/STOCK_ARCHIVE/name
                if old.resolve() != old or destination.resolve() != destination or destination.exists():
                    raise ValueError('Unexpected stock source or archive path')
                old.rename(destination)
    target.chmod(0o400)

    with MOUNT(target, out/'candidate-ro') as volume:
        rc, actual_mode = CONTROL['MOUNTS']['require_path'](volume, RC)
        current = rc.stat()
        stage, stage_mode = CONTROL['MOUNTS']['require_path'](volume, HELPER)
        if (actual_mode != mode or current.st_ino != rc_stat.st_ino or rc.read_bytes() != rc_update.read_bytes()
                or stage_mode != 0o755 or pin(stage)['sha256'] != pin(helper)['sha256']
                or any(pin(volume/name)['sha256'] != digest for name, digest in preserved.items())
                or CONTROL['inspect'](volume, CONTROL['PLACEHOLDERS'],
                    STOCK_ARCHIVE if args.stock_in_inbox_only else 'Applications') != apps):
            raise ValueError('Staging changes crossed the expected root boundary')
        if args.stock_in_inbox_only:
            CONTROL['MOUNTS']['require_path'](volume, STOCK_ARCHIVE, directory=True)
            if any((volume/'Applications'/name).exists() or (volume/'Applications'/name).is_symlink()
                   for name in apps):
                raise ValueError('The full stock bundles remain visible to the system application scan')
        if coordinator_log:
            path, mode = CONTROL['MOUNTS']['require_path'](volume, IX_JOB)
            if (mode != ix_mode or path.stat().st_ino != ix_stat.st_ino
                    or path.read_bytes() != ix_file.read_bytes()):
                raise ValueError('Installation coordinator job readback differs')
        run('/usr/bin/codesign', '--verify', '--strict', stage)
        if isolated:
            installed_pid1, mode = CONTROL['MOUNTS']['require_path'](volume, PID1)
            if (mode != pid1_mode or installed_pid1.stat().st_ino != pid1_stat.st_ino
                    or pin(installed_pid1)['sha256'] != init['init']['sha256']):
                raise ValueError('Isolated PID 1 differs')
            run('/usr/bin/codesign', '--verify', '--strict', installed_pid1)
        if observe:
            installed_observer, observer_mode = CONTROL['MOUNTS']['require_path'](volume, OBSERVER)
            installed_job, job_mode = CONTROL['MOUNTS']['require_path'](volume, JOB)
            if (observer_mode != 0o755 or job_mode != 0o644
                    or pin(installed_observer)['sha256'] != observer_receipt['program']['sha256']
                    or plistlib.loads(installed_job.read_bytes()) != job):
                raise ValueError('Stock migration observer or launchd job differs')
            if original_cache is not None:
                installed_cache, mode = CONTROL['MOUNTS']['require_path'](volume, CACHE)
                if (mode != cache_mode or installed_cache.stat().st_ino != cache_stat.st_ino
                        or plistlib.loads(installed_cache.read_bytes()) != new_cache):
                    raise ValueError('Stock migration launchd cache differs')
            elif (volume/CACHE).exists() or (volume/CACHE).is_symlink():
                raise ValueError('Unexpected added launchd cache')
            run('/usr/bin/codesign', '--verify', '--strict', installed_observer)
        if migration_control:
            template, mode = CONTROL['MOUNTS']['require_path'](volume, TEMPLATE)
            st = template.stat()
            if (mode != template_mode or (st.st_ino, st.st_uid, st.st_gid) !=
                    (template_stat.st_ino, template_stat.st_uid, template_stat.st_gid)
                    or template.read_bytes() != updated_template):
                raise ValueError('First-boot Data template content or inode differs')
        run('/usr/sbin/diskutil', 'verifyVolume', volume)
    if pin(root) != stock['candidate']:
        raise ValueError('Source root changed')
    (out/'compose-receipt.json').write_text(json.dumps(dict(
        passed=True, filesystem_verified=True, root_installed=False, donor=stock['donor'],
        previous=stock['candidate'], candidate=pin(target), helper=pin(helper), helper_source=pin(src),
        compile=compile_command, unchanged=preserved, apps=apps,
        first_boot_migration_control=migration_control, isolated_migration=isolated,
        stock_in_inbox_only=args.stock_in_inbox_only, populated_observer=args.populated_observer,
        migration_stderr=args.migration_stderr, coordinator_log=coordinator_log, isolated_pid1=pin(args.isolated_pid1) if isolated else None, observer=observer_receipt), indent=2)+'\n')


if __name__ == '__main__':
    main()
