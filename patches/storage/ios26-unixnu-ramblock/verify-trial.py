#!/usr/bin/env python3
"""Bind Recovery and CDC evidence to an exact K80 retained Data trial."""
import argparse
from pathlib import Path
import re
import runpy

BUILD = runpy.run_path(str(Path(__file__).resolve().with_name('link-startup.py')))
PROTECTED_WINDOWS = ('before', 'after', 'Data', 'Data_metadata',
                     'root_first_page', 'root_before', 'root_after')


def require(condition, message):
    if not condition:
        raise ValueError(message)


def verify(scope, *, populated_control=False):
    read = BUILD['read_json']
    pin = BUILD['file_pin']
    trial = scope / 'trial'
    record = read(trial / 'run.json')
    ready = read(scope / 'ready.json')
    claim = read(trial / 'one-shot.claim.json')
    bundle = read(scope / 'bundle.json')
    preflight = read(scope / 'protected-preflight.json')
    package_path = scope.parent / 'package-review.json'
    package = read(package_path)
    tag = package['boot_tag']
    require(re.fullmatch('[a-f0-9]{32}', tag) is not None, 'Malformed package boot identity')
    require(preflight['passed'] and preflight['device_writes'] is False
            and preflight['boot_attempts'] == 0, 'Recovery preflight did not pass')
    require(record['scope'] == ready['scope'] == claim['scope'] == bundle['scope']
            and pin(scope / 'bundle.json')['sha256'] == ready['bundle_sha256']
            and record['boot_attempts'] == 1 and bundle['retries'] == 0
            and bundle['serial'] == '92988a43' and bundle['product'] == 'zorn'
            and bundle['adb_server_port'] == 5037, 'One-shot trial scope differs')
    if populated_control:
        replay_pin = package.get('populated_migration_overlay')
        require(replay_pin and package.get('backing_data_read_only') is True and
                package['persistent_mount'] and bundle['data_read_only'] is False and
                package['data_read_only'] is False, 'Expected volatile writes on retained Data')
        pins = bundle['pins']
        replay_path = Path(replay_pin['path'])
        require(pin(replay_path) == replay_pin and
                replay_pin['sha256'] == pins['populated_migration_replay']['sha256'],
                'Migration replay differs from archived scope')
        replay = read(replay_path)
        snapshot_path = Path(pins['continuity_snapshot']['archive'])
        snapshot = read(snapshot_path)
        before = read(scope / 'data-continuity.json')
        keys = ('page_count', 'bitmap_sha256', 'captured_extents_sha256')
        require(pin(snapshot_path)['sha256'] == pins['continuity_snapshot']['sha256']
                and replay['base_sha256'] == snapshot['image_sha256'] and replay['run'] == snapshot['run']
                and all(before[k] == snapshot[k] for k in keys), 'Retained Data differs from replay input')
    else:
        require(bundle['data_read_only'] and not package.get('populated_migration_overlay'),
                'Expected a read-only trial')
    require(bundle['root_read_only'] and bundle['watchdog_mode'] == 1
            and bundle['trial_seconds'] == package['trial_seconds'] == 300
            and bundle['timeout_seconds'] == package['timeout_seconds'] == 600
            and bundle['layout_change'] is False and bundle['flash'] is False,
            'Expected protected read-only watchdog trial')
    require(claim['status'] == 'consumed-no-repeat'
            and claim['boot_sha256'] == ready['boot_sha256'] == package['boot']['sha256']
            == bundle['pins']['boot']['sha256'], 'Boot digest differs across trial records')
    require(pin(package_path)['sha256'] == bundle['pins']['preflight']['sha256'], 'Package review changed')
    require(record['status'].startswith('recovered-')
            and record['recovery_identity_after']['family'] == 'TWRP',
            'The trial did not return to verified TWRP')

    windows = {}
    for name in PROTECTED_WINDOWS:
        before = pin(trial / ('before-' + name + '.bin'))
        after = pin(trial / ('after-' + name + '.bin'))
        require(before['sha256'] == after['sha256'], f'Recovery window changed: {name}')
        windows[name] = dict(before=before, after=after)

    serial_path = trial / 'serial-receipt.json'
    serial = read(serial_path)
    require(serial['boot_tag'] == tag and serial['ended'] and not serial['errors'], 'Serial observer did not finish cleanly')
    raw = trial / 'cdc.raw'
    ds_crc_rows = 0
    catalogue_stages = set()
    ramblock_samples = []
    if raw.exists():
        require(raw.stat().st_size <= 16 * 1024 * 1024, 'CDC capture exceeds the verifier limit')
        for line in raw.read_bytes().splitlines():
            if tag.encode('ascii') not in line:
                continue
            if re.search(rb'(?:^|,)ds573=00000000/00000000/00000000/7e5122ae(?:,|$)', line):
                ds_crc_rows += 1
            state = re.search(rb'(?:^|,)rbc=([0-4])(?:,|$)', line)
            if state:
                catalogue_stages.add(int(state[1]))
            sample = re.search(rb'(?:^|,)rb574=([01])/([0-9a-f]+)(?:,|$)', line)
            if sample:
                ramblock_samples.append((int(sample[1]), int(sample[2], 16)))

    before_log, after_log = [pin(trial / (name + '-log.bin')) for name in ('before', 'after')]
    require((before_log['sha256'] != after_log['sha256']) == record['log_changed'],
            'Native log change disagrees with the captured run')
    return dict(
        scope=record['scope'], boot_tag=tag, package=pin(package_path), state=pin(trial / 'run.json'),
        ready=pin(scope / 'ready.json'), claim=pin(trial / 'one-shot.claim.json'),
        bundle=pin(scope / 'bundle.json'), preflight=pin(scope / 'protected-preflight.json'),
        twrp_return_seconds=record['recovery_observed_seconds'], cdc=pin(raw) if raw.exists() else None,
        serial=pin(serial_path), protected_windows=windows, native_log=dict(before=before_log, after=after_log),
        root_mount_proven=record['root_mount_proven'], expected_raw_superblock_crc_rows=ds_crc_rows,
        ramblock_catalogue_stages=sorted(catalogue_stages), ramblock_cdc_rows=len(ramblock_samples),
        ramblock_ready=any(ready for ready, _ in ramblock_samples),
        ramblock_max_observed_reads=max((reads for _, reads in ramblock_samples), default=0),
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('scope', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    if args.output.exists():
        parser.error('choose a fresh evidence path')
    BUILD['write_json'](args.output, verify(args.scope.resolve(strict=True)))


if __name__ == '__main__':
    main()
