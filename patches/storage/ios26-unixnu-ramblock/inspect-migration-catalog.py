#!/usr/bin/env python3
"""Decode successful native file notifications and volatile Data usage for one recovered K80 boot."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import runpy


def decode(raw, tag, names):
    tags = set(re.findall(rb'(?m)^K80 GPU PROGRESS ([0-9a-f]{32}) ', raw))
    if tags != {tag.encode()} or len(names) != 57 or names != sorted(set(names)):
        raise ValueError('Expected one matching boot and the ordered 23G90 catalog')
    cadence = {int(transfer): int(age) for transfer, age in
               re.findall(rb'(?m)^K80 CAD571 (\d+) (\d+) [0-9a-f]{16}\r?$', raw)}
    group = re.compile(rb'K80 MCAT26 (\d+) ([0-9a-f]{2})' + rb' ([0-9a-f]{16})' * 4 + rb' (\d+) (\d+) (\d+)')
    previous = [0] * 9
    samples = []
    for line in raw.splitlines():
        if not line.startswith(b'K80 MCAT26 '):
            continue
        match = group.fullmatch(line)
        if not match:
            raise ValueError('Malformed catalog line')
        row = [int(value, 16 if 1 <= i <= 5 else 10) for i, value in enumerate(match.groups())]
        transfer, services, all_info, all_exec, native_info, native_exec, pages, errors, limit_errors = row
        if (transfer not in cadence or transfer <= previous[0] or services & ~31 or
                (all_info | all_exec) >> len(names) or native_info & ~all_info or native_exec & ~all_exec or
                limit_errors > errors or pages > 327680 or
                (limit_errors and pages != 327680) or
                any(old & ~new for old, new in zip(previous[1:6], row[1:6])) or
                any(old > new for old, new in zip(previous[6:], row[6:]))):
            raise ValueError('Inconsistent transfer, open masks, or volatile Data counters')
        samples.append(dict(transfer=transfer,uptime_us=cadence[transfer],services=services,
                            all_info=f'{all_info:016x}',all_exec=f'{all_exec:016x}',
                            native_info=f'{native_info:016x}',native_exec=f'{native_exec:016x}',
                            private_pages=pages,io_errors=errors,capacity_errors=limit_errors))
        previous = row
    if not samples or {s['transfer'] for s in samples} != set(cadence):
        raise ValueError('Incomplete catalog coverage for the received cadence reports')
    svc = ('datamigrator_exec','migrationpluginwrapper_exec','datamigratorhelper_exec',
           'catalog_directory_open','native_catalog_directory_open')
    def selected(mask, labels):
        return [label for bit,label in enumerate(labels) if mask & (1 << bit)]
    return dict(boot_tag=tag,samples=samples,observed=selected(previous[1],svc),
                all_manifest_opens=selected(previous[2],names),all_executable_opens=selected(previous[3],names),
                native_manifest_opens=selected(previous[4],names),native_executable_opens=selected(previous[5],names))


def decode_mounts(raw, samples):
    labels = ('legacy_call', 'getfsstat64_call', 'count_request', 'buffer_request',
              'successful_iteration', 'iteration_error', 'root_returned', 'hfs_data_returned',
              'apfs_data_returned', 'other_data_returned', 'devfs_returned', 'other_mount_returned')
    mask = (1 << len(labels)) - 1
    empty_path = 1 << 63
    observed = []
    previous = 0
    for line in raw.splitlines():
        if not line.startswith(b'K80 SMNT26 '):
            continue
        match = re.fullmatch(rb'K80 SMNT26 (\d+) ([0-9a-f]{16})', line)
        if not match:
            raise ValueError('Malformed session mount enumeration')
        value = int(match[2], 16)
        if (value & ~(mask | (mask << 24) | empty_path) or previous & ~value
                or (value >> 24 & mask and not value & empty_path)
                or (previous & empty_path and (previous & mask) != (value & mask))):
            raise ValueError('Inconsistent mount events across the first empty-path failure')
        observed.append((int(match[1]), value))
        previous = value
    if [t for t, _ in observed] != [s['transfer'] for s in samples]:
        raise ValueError('Mount reports do not cover the exact catalog transfers')
    def events(value):
        return [label for i, label in enumerate(labels) if value & (1 << i)]
    return dict(samples=[dict(transfer=t, bits=f'{v:016x}') for t, v in observed],
                first_empty_path_observed=bool(previous & empty_path),
                before_first_empty_path=events(previous & mask),
                after_first_empty_path=events(previous >> 24 & mask))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--scope', type=Path, required=True)
    args = parser.parse_args()
    scope = args.scope.resolve()
    result = runpy.run_path(str(Path(__file__).with_name('verify-trial.py')))['verify'](scope, populated_control=True)
    package = json.loads((scope.parent/'package-review.json').read_text())
    source, = (v for v in package['migration_catalog'] if Path(v['path']).name == 'ZornMigrationCatalog26.h')
    header = Path(source['path']).read_bytes()
    raw = (scope/'trial/cdc.raw').read_bytes()
    if (hashlib.sha256(header).hexdigest() != source['sha256'] or result['boot_tag'] != package['boot_tag']
            or hashlib.sha256(raw).hexdigest() != result['cdc']['sha256']):
        raise ValueError('Catalog source, build or serial identity mismatch')
    names = re.findall(r'^    "([A-Za-z0-9]+)",$', header.decode(), re.M)
    decoded = decode(raw, result['boot_tag'], names)
    if package.get('session_mount_list'):
        for member in package['session_mount_list']:
            if hashlib.sha256(Path(member['path']).read_bytes()).hexdigest() != member['sha256']:
                raise ValueError('Session mount source differs from the package')
        decoded['session_mount_list'] = decode_mounts(raw, decoded['samples'])
    print(json.dumps(decoded, indent=2))


if __name__ == '__main__':
    main()
