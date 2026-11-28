#!/usr/bin/env python3
"""Verify the serial migration samples from the exact recovered RAM-only trial."""

import argparse
import base64
import hashlib
import json
import os
from pathlib import Path
import re
import runpy

HERE = Path(__file__).resolve().parent
VERIFY = HERE.parents[2] / 'storage/ios26-unixnu-ramblock/verify-trial.py'
FLAGS = ('setup_done', 'legacy_migration_current', 'native_migration_current',
         'calculator_staged', 'weather_staged', 'calculator_installed', 'weather_installed',
         'calculator_registered', 'weather_registered')
FLAGS_V2 = FLAGS + ('calculator_staged_dir', 'weather_staged_dir',
                   'calculator_container_dir', 'weather_container_dir',
                   'calculator_placeholder', 'weather_placeholder', 'mobile_inbox')
FILEOP_ACTORS = ('unknown', 'installcoordinationd', 'installd', 'datamigrator', 'migrationpluginwrapper', 'other')
FLAGS_V4 = FLAGS_V2 + ('calculator_system_registered', 'weather_system_registered')
FILEOP_ACTIONS = ('unobserved', 'delete', 'move_to_bundle_container', 'move_elsewhere',
                  'delete_inbox', 'move_inbox')
VFS_OPERATIONS = ('unobserved', 'copyfile', 'clonefile', 'rename')


def samples(raw, tag):
    if not re.fullmatch('[a-f0-9]{32}', tag) or len(raw) > 16 * 1024 * 1024:
        raise ValueError('Invalid serial scope or archive length')
    prefix = f'K80 GPU PROGRESS {tag} '.encode()
    values = []
    for line in raw.splitlines():
        if not line.startswith(prefix):
            continue
        fields = re.findall(rb',ma=([^,\s]+)', line)
        if not fields:
            continue
        if len(fields) != 1 or not re.fullmatch(rb'[a-f0-9]{8}', fields[0]):
            raise ValueError('Malformed migration sample')
        values.append(int(fields[0], 16))
    return decode_samples(values)


def sample_sequence(value):
    return (value & 0xffffff) >> (18 if value >> 24 == 4 else 16)


def decode_samples(values):
    rows = {}
    version = None
    for value in values:
        sample_version = value >> 24
        if version is None:
            version = sample_version
        names = {1: FLAGS, 2: FLAGS_V2, 4: FLAGS_V4}.get(sample_version)
        sequence_shift = 18 if sample_version == 4 else 16
        sequence = sample_sequence(value)
        if (not names or sample_version != version or not 1 <= sequence <= 24
                or value & (((1 << sequence_shift) - 1) ^ ((1 << len(names)) - 1))):
            raise ValueError('Invalid migration sample version, flags or sequence')
        evidence = {name: bool(value & (1 << bit)) for bit, name in enumerate(names)}
        if sequence in rows:
            if rows[sequence] != evidence:
                raise ValueError('Conflicting migration sample')
            continue
        if rows and sequence < max(rows):
            raise ValueError('Migration samples are out of order')
        if any(evidence[f'{app}_registered'] and not evidence[f'{app}_installed']
               for app in ('calculator', 'weather')):
            raise ValueError('A registered container lacks its verified executable')
        if version in (2, 4) and any(
                (evidence[f'{app}_staged'] and not evidence[f'{app}_staged_dir'])
                or (evidence[f'{app}_installed'] and not evidence[f'{app}_container_dir'])
                for app in ('calculator', 'weather')):
            raise ValueError('An executable was reported without its bundle directory')
        if version == 4 and any(sum(evidence[f'{app}_{field}'] for field in
                ('system_registered', 'registered', 'placeholder')) > 1 for app in ('calculator', 'weather')):
            raise ValueError('One proxy returned conflicting active paths')
        rows[sequence] = evidence
    return rows


def file_operations(raw, prefix):
    values = []
    for line in raw.splitlines():
        if not line.startswith(prefix):
            continue
        fields = re.findall(rb',mf=([^,\s]+)', line)
        if not fields:
            continue
        if len(fields) != 1 or not re.fullmatch(rb'[a-f0-9]{8}', fields[0]):
            raise ValueError('Malformed migration file-operation sample')
        values.append(int(fields[0], 16))
    return decode_file_operations(values)


def decode_file_operations(values):
    last = None
    for value in values:
        if value & 0x7fff0000 or (last is not None and last & value != last):
            raise ValueError('Invalid or regressed file-operation sample')
        for shift in (0, 8):
            old = 0 if last is None else (last >> shift) & 0xff
            event = (value >> shift) & 0xff
            if (old and event != old) or (event and not (
                0 < (event >> 4) < len(FILEOP_ACTORS) and
                0 < (event & 0xf) < len(FILEOP_ACTIONS))):
                raise ValueError('Invalid or changed first file operation')
        last = value
    if last is None:
        return None
    events = {}
    for app, shift in (('calculator', 0), ('weather', 8)):
        event = (last >> shift) & 0xff
        if event:
            events[app] = dict(actor=FILEOP_ACTORS[event >> 4], action=FILEOP_ACTIONS[event & 0xf])
    return dict(listener_registered=bool(last & 0x80000000), first_events=events)


def observed_path_mask(raw, prefix):
    previous = None
    for line in raw.splitlines():
        if not line.startswith(prefix):
            continue
        fields = re.findall(rb',mx=([^,\s]*)', line)
        if not fields:
            continue
        if len(fields) != 1 or not re.fullmatch(rb'(?:[a-f0-9]|4000|[8c][0-3][a-f0-9]{2})', fields[0]):
            raise ValueError('Invalid migration path mask')
        mask = int(fields[0], 16)
        if previous is not None and (previous & mask) != previous:
            raise ValueError('Migration path mask lost an observed path')
        previous = mask
    return previous


def observed_exec_paths(mask):
    paths = ('/usr/libexec/usermanagerd', '/redwood/sbin/zorn-stage-stock-apps',
             '/sbin/launchd.ios', '/usr/libexec/zorn-app-check',
             '/System/Library/PrivateFrameworks/DataMigration.framework/XPCServices/'
             'com.apple.datamigrator.xpc/com.apple.datamigrator')
    return None if mask is None else [path for bit, path in enumerate(paths) if mask & (1 << bit)]


def native_migration_file_opens(mask):
    if mask is None or not (mask & 0x8000):
        return None
    paths = ('SystemAppMigrator binary', 'migration Calculator Info.plist', 'migration Weather Info.plist',
             'installer Calculator Info.plist', 'installer Weather Info.plist')
    return [path for bit, path in enumerate(paths, 5) if mask & (1 << bit)]


def initial_staging(raw, prefix):
    snapshot = None
    for line in raw.splitlines():
        if not line.startswith(prefix):
            continue
        fields = re.findall(rb',mb=([^,\s]*)', line)
        if not fields:
            continue
        if len(fields) != 1 or not re.fullmatch(rb'[0-9a-f]{8}', fields[0]):
            raise ValueError('Malformed initial staging sample')
        value = int(fields[0], 16)
        if value == 0 and snapshot is None:
            continue
        if value & ~0x618 != 0x03000000 or (snapshot is not None and value != snapshot):
            raise ValueError('Invalid or changed initial staging sample')
        for mask, directory in ((8, 512), (16, 1024)):
            if value & mask and not value & directory:
                raise ValueError('A staged executable requires its bundle directory')
        snapshot = value
    if snapshot is None:
        return None
    return {FLAGS_V2[i]: bool(snapshot & (1 << i)) for i in (3, 4, 9, 10)}


def migration_exits(raw, prefix):
    last = None
    for line in raw.splitlines():
        if not line.startswith(prefix):
            continue
        fields = re.findall(rb',me=([^,\s]*)', line)
        if not fields:
            continue
        if len(fields) != 1 or not re.fullmatch(rb'(?:00000|1[a-f0-9]{4})/(?:00000|1[a-f0-9]{4})', fields[0]):
            raise ValueError('Invalid migration exit status')
        values = [int(word, 16) for word in fields[0].split(b'/')]
        if last and any(old and old != new for old, new in zip(last, values)):
            raise ValueError('Latched migration exit status changed')
        last = values
    if last is None:
        return None
    result = {}
    for role, value in zip(('stager', 'observer'), last):
        if value:
            status = value & 0xffff
            result[role] = dict(wait_status=status,
                                exit_code=os.WEXITSTATUS(status) if os.WIFEXITED(status) else None,
                                signal=os.WTERMSIG(status) if os.WIFSIGNALED(status) else None)
    return result


def filesystem_errors(raw, prefix):
    observed = None
    errors = {}
    for line in raw.splitlines():
        if not line.startswith(prefix):
            continue
        fields = re.findall(rb',mfe=([^,\s]+)', line)
        if not fields:
            continue
        if len(fields) != 1 or not re.fullmatch(rb'[a-f0-9]{8}', fields[0]):
            raise ValueError('Malformed migration VFS sample')
        observed = True
        value = int(fields[0], 16)
        for app, shift in (('calculator', 0), ('weather', 16)):
            event = (value >> shift) & 0xffff
            if not event and app not in errors:
                continue
            operation, error = event >> 8, event & 0xff
            if not 0 < operation < len(VFS_OPERATIONS) or not error:
                raise ValueError('Invalid migration VFS error')
            row = dict(operation=VFS_OPERATIONS[operation], darwin_errno=error)
            if errors.setdefault(app, row) != row:
                raise ValueError('A latched migration VFS error changed')
    return errors if observed else None


def coordinator_summary(transfers, file_events):
    if not transfers:
        return None
    value = next(reversed(transfers.values()))
    names = ('bundle_identifier', 'placeholder_removability_query', 'MIInstallerErrorDomain_191',
             'IXErrorDomain_56', 'migrationpluginwrapper_same_line', 'coordinator_intent_same_line',
             'other_error_domain')
    result = dict(stderr_observed=bool(value & 0x10000),
                  outcomes={app: [name for bit, name in enumerate(names)
                                  if value & (1 << (shift + bit))]
                            for app, shift in (('calculator', 0), ('weather', 8))})
    if file_events:
        result.update(coordinator_exec_observed=bool(value & 0x20000),
                      staging_helper_open_observed=bool(value & 0x40000),
                      launch_or_service_open_observed=bool(value & 0x80000))
    return result


def populated_samples(raw, tag):
    tags = set(re.findall(rb'^K80 GPU PROGRESS ([0-9a-f]{32}) ', raw, re.M))
    if tags != {tag.encode()}:
        raise ValueError('Serial stream must identify only this kernel')
    sequence = -1
    cadence = None
    mask = 0
    operations = []
    registrations = {}
    installer = {}
    reports = {}
    coordinator = {}
    coordinator_version = None
    migration_text = []
    for line in raw.splitlines():
        if line.startswith(b'K80 CAD571 '):
            cadence = int(line.split()[2])
        if line.startswith(b'K80 MIGTEXT '):
            match = re.fullmatch(rb'K80 MIGTEXT (\d+) (\d+) (\d+) (\d+) (\d+) ([01]) ([A-Za-z0-9+/=]+)', line)
            if not match or int(match[1]) != cadence or cadence not in reports:
                raise ValueError('Invalid migration text transfer')
            transfer, index, total, dropped, size, truncated = map(int, match.groups()[:6])
            payload = base64.b64decode(match[7], validate=True)
            if (index != len(migration_text) or not index < total <= 16 or not 1 <= size <= 511
                    or len(payload) != size or b'\0' in payload
                    or (migration_text and (transfer <= migration_text[-1]['transfer']
                        or total < migration_text[-1]['total'] or dropped < migration_text[-1]['dropped']))):
                raise ValueError('Migration text order or bounds differ')
            migration_text.append(dict(transfer=transfer,index=index,total=total,dropped=dropped,
                                       bytes=size,truncated=bool(truncated),
                                       base64=match[7].decode(),text=payload.decode('utf-8', errors='replace')))
            continue
        if line.startswith((b'K80 IXLOG ', b'K80 IXLOG2 ')):
            version = 2 if line.startswith(b'K80 IXLOG2 ') else 1
            if coordinator_version not in (None, version):
                raise ValueError('Mixed coordinator protocol versions')
            coordinator_version = version
            match = re.fullmatch(rb'K80 IXLOG2? ([0-9]+) ([0-9a-f]{5})', line)
            if not match or int(match[1]) != cadence or cadence not in reports or cadence in coordinator:
                raise ValueError('Invalid coordinator transfer')
            value = int(match[2], 16)
            previous = next(reversed(coordinator.values())) if coordinator else 0
            missing_identifier = any((value >> shift) & 0x7e and not (value >> shift) & 1
                                     for shift in (0, 8))
            allowed = 0xf7f7f if version == 2 else 0x17f7f
            if value & ~allowed or previous & ~value or (value & 0xffff and not value & 0x10000) or missing_identifier:
                raise ValueError('Invalid coordinator log flags')
            coordinator[cadence] = value
            continue
        if line.startswith(b'K80 LSPROBE '):
            match = re.fullmatch(rb'K80 LSPROBE ([0-9]+) ([0-9a-f]{8})', line)
            if not match or int(match[1]) != cadence or cadence not in installer or cadence in reports:
                raise ValueError('Invalid LaunchServices sample transfer')
            reports[cadence] = int(match[2], 16)
            continue
        if line.startswith(b'K80 MISTATE '):
            match = re.fullmatch(rb'K80 MISTATE ([0-9]+) ([a-f0-9]{2})', line)
            if not match or int(match[1]) != cadence or cadence not in registrations or cadence in installer:
                raise ValueError('Invalid installer transfer')
            observed = int(match[2], 16)
            previous = next(reversed(installer.values())) if installer else 0
            if observed & ~0x3f or previous & ~observed:
                raise ValueError('Invalid or regressed installer result')
            installer[cadence] = observed
            continue
        if line.startswith(b'K80 LSREG '):
            match = re.fullmatch(rb'K80 LSREG ([0-9]+) ([a-f0-9]{4})', line)
            if not match or int(match[1]) != cadence or cadence != sequence or cadence in registrations:
                raise ValueError('Invalid registrar transfer')
            observed = int(match[2], 16)
            previous = next(reversed(registrations.values())) if registrations else 0
            if observed & ~0x1fff or previous & ~observed:
                raise ValueError('Invalid or regressed registrar result')
            registrations[cadence] = observed
            continue
        if not line.startswith(b'K80 MIG '):
            continue
        match = re.fullmatch(rb'K80 MIG ([0-9]+) ([a-f0-9]{8}) ([a-f0-9]{4})', line)
        if not match:
            raise ValueError('Malformed populated migration transfer')
        transfer = int(match[1])
        path_mask = int(match[3], 16)
        if transfer != cadence or transfer <= sequence or path_mask & ~0x83ff or mask & ~path_mask:
            raise ValueError('Migration transfer identity, order or path mask differs')
        operations.append(int(match[2], 16))
        sequence, mask = transfer, path_mask
    if not operations:
        raise ValueError('No populated migration transfers captured')
    registration = None
    if registrations:
        observed = next(reversed(registrations.values()))
        states = ('placeholder', 'valid_system_path', 'valid_container_path', 'other')
        registration = dict(transfers=len(registrations), finished=bool(observed & 0x1000),
            outcomes={app: [state for bit, state in enumerate(states) if observed & (1 << (4*i+bit))]
                      for i, app in enumerate(('calculator', 'weather', 'settings'))})
    installer_events = ('empty_bundle_scan', 'nonempty_bundle_scan', 'same_build_skipped',
                        'previous_build_missing', 'migration_complete', 'completion_queried')
    installer_state = ([name for bit, name in enumerate(installer_events)
                        if next(reversed(installer.values())) & (1 << bit)] if installer else None)
    return dict(transfers=len(operations), last_transfer=sequence, registrar=registration,
                migration_text=migration_text,
                installer_events=installer_state, coordinator=coordinator_summary(coordinator, coordinator_version == 2),
                coordinator_transfers=coordinator,
                late_registration_samples=decode_samples(v for v in reports.values() if v),
                late_sample_transfers={seq: sample_sequence(v) for seq, v in reports.items()},
                file_operations=decode_file_operations(operations),
                observed_exec_paths=observed_exec_paths(mask),
                native_migration_file_opens=native_migration_file_opens(mask))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('scope', type=Path)
    parser.add_argument('out', type=Path)
    parser.add_argument('--populated-control', action='store_true')
    args = parser.parse_args()
    scope = args.scope.resolve(strict=True)
    verify = runpy.run_path(str(VERIFY))['verify']
    record = verify(scope, populated_control=args.populated_control)
    package = json.loads((scope.parent/'package-review.json').read_text())
    if not args.populated_control and not package.get('isolated_migration'):
        raise ValueError('Expected an exact recovered isolated migration trial')
    raw = (scope/'trial/cdc.raw').read_bytes()
    if hashlib.sha256(raw).hexdigest() != record['cdc']['sha256']:
        raise ValueError('Serial capture changed during verification')
    if args.populated_control:
        if not package.get('stock_migration_fileops') or not record['ramblock_ready']:
            raise ValueError('Expected mounted migration input and native file notifications')
        result = dict(boot_tag=record['boot_tag'], recovery_seconds=record['twrp_return_seconds'],
                      protected_windows=len(record['protected_windows']), serial=record['cdc'],
                      **populated_samples(raw, record['boot_tag']))
        with args.out.open('x') as output:
            json.dump(result, output, indent=2)
            output.write('\n')
        print(json.dumps(result, indent=2))
        return
    rows = samples(raw, record['boot_tag'])
    last = rows[max(rows)] if rows else {}
    prefix = f'K80 GPU PROGRESS {record["boot_tag"]} '.encode()
    paths = observed_path_mask(raw, prefix)
    # The GPU progress formatter already uses mr for the Metal result. The
    # legacy RamBlock field is identified by its position next to its catalogue.
    stages = [int(value) for line in raw.splitlines() if line.startswith(prefix)
              for value in re.findall(rb',rbc=[0-4],(?:rms|mr)=([0-9]{1,2})(?=,|$)', line)]
    if any(stage > 11 for stage in stages):
        raise ValueError('Unknown isolated RamBlock stage')
    result = dict(boot_tag=record['boot_tag'], recovery_seconds=record['twrp_return_seconds'],
                  protected_windows=len(record['protected_windows']), serial=record['cdc'],
                  root_mount_proven=record['root_mount_proven'], ramblock_ready=record['ramblock_ready'],
                  ramblock_max_observed_reads=record['ramblock_max_observed_reads'],
                  ramblock_start_stages=list(dict.fromkeys(stages)),
                  file_operations=file_operations(raw, prefix),
                  observed_exec_paths=observed_exec_paths(paths),
                  native_migration_file_opens=native_migration_file_opens(paths),
                  platform_uuid_publication_seen=paths is not None and bool(paths & 0x4000),
                  migration_exits=migration_exits(raw, prefix),
                  initial_staging=initial_staging(raw, prefix),
                  filesystem_errors=filesystem_errors(raw, prefix),
                  samples=rows, final=last, observation_available=bool(rows),
                  native_stock_registration_proven=bool(record['root_mount_proven'] and last.get('setup_done')
                      and all(last.get(f'{app}_registered') or last.get(f'{app}_system_registered')
                              for app in ('calculator', 'weather'))))
    with args.out.open('x') as output:
        json.dump(result, output, indent=2)
        output.write('\n')
    print(json.dumps({k:v for k,v in result.items() if k != 'samples'}, indent=2))


if __name__ == '__main__':
    main()
