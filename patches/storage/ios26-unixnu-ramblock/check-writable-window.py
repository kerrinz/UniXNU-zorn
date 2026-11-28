#!/usr/bin/env python3
"""Hash the proposed iOS26 Data window in verified Recovery, without exporting its contents."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import runpy
import time

DEVICE = '/dev/block/by-name/unixnu'


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def read(path):
    return json.loads(path.read_text())


def pin(row):
    source = Path(row['path'])
    archive = Path(row['archive'])
    if digest(source) != row['sha256'] or digest(archive) != row['sha256']:
        raise ValueError('A verified v583 input changed')
    return archive


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--scope', type=Path, required=True)
    parser.add_argument('--report', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    scope = args.scope.resolve(strict=True)
    bundle = read(scope / 'live-bundle.json')
    pins = bundle['pins']
    launcher = scope / 'start.py'
    if pin(pins['entry']).read_bytes() != launcher.read_bytes():
        raise ValueError('The fixed v583 launcher differs')
    if (bundle['serial'], bundle['product'], bundle['adb_server_port']) != ('92988a43', 'zorn', 5037):
        raise ValueError('The verified device identity differs')
    api = runpy.run_path(str(launcher))
    state = api['load'](api['CURRENT'])
    api['assert_idle'](state)
    api['host_owner']()
    io = api['Transport'](adb_server_port=5037)
    pin(pins['adb_binary'])
    io.adb = pins['adb_binary']['path']
    io.deadline = time.monotonic() + 500
    api['require_existing_adb'](io)

    info = read(args.report)['storage']
    descriptor = read(pin(pins['storage_descriptor']))
    reference = pin(pins['reference_primary_GPT']).read_bytes()
    checker = pin(pins['inspect-ios26-gpt-storage.py'])
    checker_source = Path(pins['inspect-ios26-gpt-storage.py']['path'])
    if checker.read_bytes() != checker_source.read_bytes():
        raise ValueError('The GPT checker differs')
    capture = runpy.run_path(str(checker_source))['capture_recovery_inputs']
    out = args.out.resolve()
    out.mkdir()
    gpt = capture(io, reference, descriptor, out)
    partition = gpt['iOS_partition']
    sector = info['sector_bytes']
    first, end = info['relative_first_lba'], info['relative_end_exclusive']
    count = end - first
    if (not gpt['verified'] or partition['name'] != 'unixnu' or sector != 4096
            or gpt['fixed_log_absolute_lba'] != partition['first_lba'] + info['log_relative_lba']
            or info['old_read_only_overlay_end_exclusive'] >= info['verified_root_end_exclusive']
            or not info['verified_root_end_exclusive'] < first < end <= partition['last_lba'] - partition['first_lba'] + 1
            or (first, count) != (15466496, 1048609)
            or (partition['first_lba'] + first, partition['first_lba'] + end)
                != (info['absolute_first_lba'], info['absolute_end_exclusive'])):
        raise ValueError('The proposed range differs from the qualified layout')

    def offline_volume():
        lines = io.adb_call('shell', 'cat', '/proc/self/mountinfo').splitlines()
        if not lines or any(len(row.split()) < 10 or row.split()[2] == '8:35'
                            or '/dev/block/sda35' in row or DEVICE in row for row in lines):
            raise ValueError('The qualified unixnu partition is mounted or mount state is unclear')

    offline_volume()
    api['protected_recovery'](io, pins, bundle['accepted_recovery'])
    if api['load'](api['CURRENT']) != state:
        raise ValueError('The device scope changed')
    receipt = io.adb_call('shell', f'set -o pipefail; dd if={DEVICE} bs=4096 skip={first} count={count} | sha256sum',
                          timeout=420)
    sums = re.findall(r'^([0-9a-f]{64})\s+-\s*$', receipt, re.M)
    exact_blocks = re.findall(r'^(\d+)\+0 records in$', receipt, re.M)
    if len(sums) != 1 or exact_blocks != [str(count)]:
        raise ValueError('Recovery did not report a full bounded read')
    blank = hashlib.sha256()
    zeros = bytes(1048576)
    size = count * sector
    for _ in range(size // len(zeros)):
        blank.update(zeros)
    blank.update(zeros[:size % len(zeros)])
    offline_volume()
    (out / 'after').mkdir()
    after = capture(io, reference, descriptor, out / 'after')
    api['protected_recovery'](io, pins, bundle['accepted_recovery'])
    if after['iOS_partition'] != partition or after['recovery_identity'] != gpt['recovery_identity'] or api['load'](api['CURRENT']) != state:
        raise ValueError('The partition, Recovery identity or device scope changed')
    result = dict(read_only=True, device_writes=False, device_boots=0, device='92988a43',
                  adb_server_port=5037, recovery=gpt['recovery_identity'],
                  absolute_first_lba=partition['first_lba'] + first, sectors=count,
                  bytes_read=size, observed_sha256=sums[0], all_zero_sha256=blank.hexdigest(),
                  all_zero=sums[0] == blank.hexdigest(), verified_gpt_before_and_after=True,
                  source_report_sha256=digest(args.report), firmware_changes=False)
    (out / 'receipt.json').write_text(json.dumps(result, indent=2) + '\n')
    print(json.dumps(result))


if __name__ == '__main__':
    main()
