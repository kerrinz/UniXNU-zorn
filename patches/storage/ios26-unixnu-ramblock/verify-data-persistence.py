#!/usr/bin/env python3
"""Compare two independently recovered K80 persistent Data trials and on-disk witnesses."""

import argparse
import base64
import hashlib
import json
from pathlib import Path
import re
import runpy
import tempfile

SNAPSHOT = runpy.run_path(str(Path(__file__).with_name('verify-data-snapshot.py')))


def load(path):
    return json.loads(path.read_text())


def archived_json(scope, role):
    pin = load(scope / 'bundle.json')['pins'][role]
    archive = Path(pin['archive'])
    if archive != scope / 'archive' / role or SNAPSHOT['digest'](archive) != pin['sha256']:
        raise ValueError('Archived input changed: ' + role)
    return load(archive)


def inspect(scope, snapshot):
    identity = load(scope / 'record-id.json')
    bundle = load(scope / 'bundle.json')
    ready = load(scope / 'ready.json')
    run = load(scope / 'trial/run.json')
    serial = load(scope / 'trial/serial-receipt.json')
    claim = load(scope / 'trial/one-shot.claim.json')
    proof = load(snapshot / 'template-proof.json')
    binding = SNAPSHOT['FORMAT']['apfs_identity'](archived_json(scope, 'link_receipt').get('retained_apfs'))
    if SNAPSHOT['FORMAT']['apfs_identity'](proof.get('retained_apfs')) != binding:
        raise ValueError('Mounted filesystem differs from the linked Data provider')
    raw = (scope / 'trial/cdc.raw').read_bytes()
    tag = identity['run_id']
    if (not re.fullmatch('[0-9a-f]{32}', tag) or tag != serial['boot_tag']
            or serial['errors'] or serial['ended'] is not True
            or ready['scope'] != bundle['scope'] or claim['scope'] != bundle['scope']
            or run['scope'] != bundle['scope'] or proof['run'] != bundle['scope']
            or claim['boot_sha256'] != identity['boot_sha256'] or ready['boot_sha256'] != identity['boot_sha256']
            or run['fastboot_returned_success'] is not True or run['boot_attempts'] != 1
            or not run['status'].startswith('recovered-') or run['recovery_observed_seconds'] > 600
            or run['BCB']['full_page_readback'] is not True or run['BCB']['tail_preserved'] is not True
            or proof['read_only_mount'] is not True):
        raise ValueError('Independent boot, serial, recovery and snapshot identifiers must agree')

    rows = [row for row in raw.splitlines() if row.startswith(b'K80 GPU PROGRESS ' + tag.encode() + b' ')]
    launched = False
    ramblock_reads = 0
    for row in rows:
        block = re.search(rb',rb574=1/([0-9a-f]+),rbc=2,', row)
        if block:
            ramblock_reads = max(ramblock_reads, int(block[1], 16))
        app = re.search(rb',mt=([a-zA-Z0-9+/=]*),', row)
        if app and b'loaded into backboardd (pid ' in base64.b64decode(app[1], validate=True):
            launched = True
    if not launched or not ramblock_reads:
        raise ValueError('The exact persistent boot lacks the RamBlock and backboardd progression')
    return dict(tag=tag, boot_sha256=identity['boot_sha256'], ramblock_read_counter=ramblock_reads, binding=binding,
                cdc_sha256=hashlib.sha256(raw).hexdigest(), proof=proof,
                recovery_seconds=run['recovery_observed_seconds'],
                seed_sha256=bundle['pins']['data_seed']['sha256'],
                header_sha256=bundle['pins']['data_header26']['sha256'])


def before_boot(scope, binding):
    prior = archived_json(scope, 'continuity_snapshot')
    measured = load(scope / 'data-continuity.json')
    if (set(measured) != {'page_count', 'bitmap_sha256', 'captured_extents_sha256'}
            or not all(prior[k] == v for k, v in measured.items())
            or SNAPSHOT['FORMAT']['apfs_identity'](prior.get('retained_apfs')) != binding):
        raise ValueError('Device preboot pages differ from the archived Data snapshot')
    if any((scope / 'trial' / name).exists() for name in ('data-header.claim.json', 'data-reset.claim.json')):
        raise ValueError('The resume trial initialized or reset its store')
    return prior


def read_witness(receipt, record, proof, binding, work, mount, witness):
    image = SNAPSHOT['FORMAT']['checked_image'](receipt, record, 4 << 30)
    if (record['run'] != proof['run'] or record['image_sha256'] != proof['image_sha256']
            or record['page_count'] != proof['overlay_pages'] or proof['read_only_mount'] is not True
            or SNAPSHOT['FORMAT']['apfs_identity'](record.get('retained_apfs')) != binding
            or SNAPSHOT['FORMAT']['apfs_identity'](proof.get('retained_apfs')) != binding
            or SNAPSHOT['digest'](image) != record['image_sha256']):
        raise ValueError('Captured Data differs from the volume inspection')
    if binding:
        if proof.get('skipsetup') is not True or proof['journal_replay_on_local_clone']:
            raise ValueError('Expected a directly mounted APFS snapshot with skipsetup')
        mounted = SNAPSHOT['apfs_image'](image, work / mount, binding, owners=False)
    else:
        if proof['journal_replay_on_local_clone']:
            replay = receipt.with_name('journal-replay.hfsx')
            if (replay.resolve(strict=True) != replay or not replay.is_file() or replay.samefile(image)
                    or replay.stat().st_mode & 0o222 or replay.stat().st_size != image.stat().st_size):
                raise ValueError('Expected the independent immutable HFSX journal-replay image')
            image = replay
        stage = runpy.run_path(str(SNAPSHOT['GPU'] / 'stage-root.py'))
        mounted = stage['donor_image'](image, work / mount, owners=False)
    inspected_hash = SNAPSHOT['digest'](image) if proof['journal_replay_on_local_clone'] else record['image_sha256']
    if proof['inspected_image_sha256'] != inspected_hash:
        raise ValueError('The inspected filesystem image changed')
    with mounted as volume:
        return SNAPSHOT['file_witness'](volume, witness)


def compare_session(before, first, second):
    if (not first['present'] or first != second or before == first or before['path'] != first['path']):
        raise ValueError('Expected a file created or changed during the first boot and retained on the second')
    return first


def retained_session(args, first, second):
    binding = first['binding']
    preceding = before_boot(args.second, binding)
    first_raw = load(args.first_snapshot / 'snapshot.json')
    second_raw = load(args.second_snapshot / 'snapshot.json')
    if preceding != first_raw or archived_json(args.second, 'first_data_snapshot') != first['proof']:
        raise ValueError('The second boot must resume the exact Data captured after the first boot')
    prior_proof = archived_json(args.first, 'first_data_snapshot')
    pins = load(args.first / 'bundle.json')['pins']
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory).resolve()
        if 'converted_data_expected' in pins:
            expected = archived_json(args.first, 'converted_data_expected')
            if (expected['source_run'] != prior_proof['run'] or expected['source_image_sha256'] != prior_proof['image_sha256']
                    or expected['source_snapshot_sha256'] != pins['conversion_source_snapshot']['sha256']
                    or expected['header_sha256'] != first['header_sha256']
                    or any((args.first / 'trial' / name).exists() for name in ('data-header.claim.json', 'data-reset.claim.json'))):
                raise ValueError('Source or seed for the converted first boot differs')
            converted = runpy.run_path(str(Path(__file__).resolve().parent.parent / 'ios26-apfs-volume/converted_store.py'))
            area = converted['baseline_image'](expected, binding, load(args.first / 'data-continuity.json'))
            with SNAPSHOT['apfs_image'](area, work / 'before', binding, owners=False) as volume:
                initial = SNAPSHOT['file_witness'](volume, args.witness)
        else:
            before = before_boot(args.first, binding)
            initial = read_witness(Path(pins['continuity_snapshot']['path']), before, prior_proof,
                                   binding, work, 'before', args.witness)
        captures = [(args.first_snapshot / 'snapshot.json', first_raw, first['proof'], 'first'),
                    (args.second_snapshot / 'snapshot.json', second_raw, second['proof'], 'second')]
        witnesses = [read_witness(path, raw, proof, binding, work, label, args.witness)
                     for path, raw, proof, label in captures]
    return compare_session(initial, *witnesses)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--first', type=Path, required=True)
    parser.add_argument('--first-snapshot', type=Path, required=True)
    parser.add_argument('--second', type=Path, required=True)
    parser.add_argument('--second-snapshot', type=Path, required=True)
    parser.add_argument('--witness', help='mobile-relative file to verify across two Data resume boots')
    args = parser.parse_args()
    args.first, args.second = args.first.resolve(strict=True), args.second.resolve(strict=True)
    args.first_snapshot = args.first_snapshot.resolve(strict=True)
    args.second_snapshot = args.second_snapshot.resolve(strict=True)
    first = inspect(args.first, args.first_snapshot)
    second = inspect(args.second, args.second_snapshot)
    if (first['tag'] == second['tag'] or first['boot_sha256'] == second['boot_sha256']
            or first['seed_sha256'] != second['seed_sha256'] or first['header_sha256'] != second['header_sha256']
            or first['binding'] != second['binding']
            or (args.second / 'trial/data-header.claim.json').exists()):
        raise ValueError('Expected distinct temporary boots of the same persistent store')
    result = {}
    if args.witness:
        result['session_file'] = retained_session(args, first, second)
        if first['binding']:
            result['retained_apfs'] = first['binding']
    elif first['binding']:
        raise ValueError('Retained APFS verification requires a session file')
    elif not load(args.first / 'trial/data-header.result.json')['verified']:
        raise ValueError('Expected a verified first HFSX header initialization')
    marker = ('marker_sha256', 'marker_inode', 'marker_birthtime', 'marker_mtime', 'marker_size')
    if any(first['proof'][key] != second['proof'][key] for key in marker):
        raise ValueError('The original on-disk Data template stamp was replaced')
    shared = set(first['proof']['container_id_hashes']) & set(second['proof']['container_id_hashes'])
    if not shared:
        raise ValueError('No matching system-generated app or app-group container identity')
    print(json.dumps(dict(first_boot=first['tag'], resumed_boot=second['tag'],
        first_recovery_seconds=first['recovery_seconds'], resumed_recovery_seconds=second['recovery_seconds'],
        data_template_marker_preserved=True, persistent_container_ids=len(shared), **result), indent=2))


if __name__ == '__main__':
    main()
