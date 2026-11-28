#!/usr/bin/env python3
"""Rehearse the K80 HFSX-to-APFS store transition and rollback on a private file clone."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import runpy
import subprocess
import tempfile

import retained_transition as transition

HERE = Path(__file__).resolve().parent
STORE = runpy.run_path(str(HERE / 'prepare-retained-store.py'))
CAPTURE = runpy.run_path(str(HERE.parent / 'ios26-unixnu-ramblock/capture-data-overlay.py'))
RECOVERY = runpy.run_path(str(HERE.parent / 'ios26-unixnu-ramblock/persistent-data-recovery.py'))
PAGE = RECOVERY['BLOCK']
SIZE = RECOVERY['PAGES'] * PAGE


def load(path):
    if not path.is_file():
        raise ValueError(f'Expected a local receipt: {path}')
    return json.loads(path.read_text())


def metadata(path):
    if not path.is_file() or path.is_symlink() or path.stat().st_size != PAGE * (1 + RECOVERY['BITMAP_BLOCKS']):
        raise ValueError('Expected the regular local store header and bitmap')
    data = path.read_bytes()
    RECOVERY['verify_header'](data[:PAGE], data[24:56].hex())
    return data


def reopen(check, seed, prefix, area, expected, count):
    result = subprocess.check_output([check, seed, prefix, area], text=True).split()
    if result != [expected, str(count)]:
        raise ValueError('Cold reopen disagrees with the Recovery image or populated page count')
    return result[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('source-snapshot', 'source-metadata', 'source-seed', 'target-store', 'target-seed', 'ramblock', 'out'):
        parser.add_argument('--' + name, type=Path, required=True)
    parser.add_argument('--undo-journal', type=Path, help='save the rollback bytes at a new local path')
    parser.add_argument('--check-restarts', action='store_true', help='interrupt host writes at payload, bitmap and header boundaries')
    args = parser.parse_args()
    for seed in (args.source_seed, args.target_seed):
        if not seed.is_file() or seed.is_symlink() or not 32 <= seed.stat().st_size <= 256 << 20:
            raise ValueError('Expected a regular packed installation seed')
    source_path = args.source_snapshot.resolve(strict=True)
    snapshot = load(source_path)
    old = CAPTURE['FORMAT']['checked_image'](source_path, snapshot, SIZE)
    target = load(args.target_store)
    area = STORE['image'](Path(target['page_area']))
    exported = load(area.with_name('export.json'))
    proof_path = source_path.with_name('template-proof.json')
    proof = load(proof_path)
    digest = STORE['digest']
    if (snapshot.get('retained_apfs') is not None or proof['run'] != snapshot['run']
            or proof['image_sha256'] != snapshot['image_sha256'] or proof['read_only_mount'] is not True
            or exported['snapshot'] != {'path': str(proof_path), 'sha256': digest(proof_path)}
            or exported['source_physical_sha256'] != snapshot['image_sha256']
            or exported['previous_hfsx_sha256'] != proof['inspected_image_sha256']
            or exported['candidate'] != {'path': str(area), 'bytes': SIZE, 'sha256': target['page_area_sha256']}
            or target['volume_uuid'] != exported['volume_uuid'] or area.stat().st_mode & 0o222
            or digest(old) != snapshot['image_sha256'] or digest(area) != target['page_area_sha256']):
        raise ValueError('Expected an APFS export of this exact HFSX Recovery snapshot')
    old_meta = metadata(args.source_metadata)
    target_prefix = args.target_store.resolve(strict=True).with_name('header-and-bitmap.bin')
    new_meta = metadata(target_prefix)
    old_bits, new_bits = old_meta[PAGE:], new_meta[PAGE:]
    old_count = sum(x.bit_count() for x in old_bits)
    new_count = sum(x.bit_count() for x in new_bits)
    if (hashlib.sha256(old_bits).hexdigest() != snapshot['bitmap_sha256'] or old_count != snapshot['page_count']
            or digest(target_prefix) != target['metadata_sha256'] or new_count != target['retained_pages']
            or target['seed_identity'] != new_meta[24:56].hex() or new_meta[24:56] == old_meta[24:56]
            or digest(args.target_seed) != target['seed_sha256']):
        raise ValueError('Seed, store metadata or Recovery bitmap mismatch')

    out = args.out.absolute()
    if os.path.lexists(out):
        raise FileExistsError(out)
    with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
        work = Path(tmp)
        check = work / 'check-retained-store'
        STORE['build_reader'](args.ramblock.resolve(strict=True), check)
        clone = work / 'page-area.raw'
        CAPTURE['clone_image'](old, clone)
        if clone.samefile(old) or clone.samefile(area):
            raise ValueError('Expected a private filesystem clone')
        prefix = work / 'working-metadata.bin'
        prefix.write_bytes(old_meta)
        initial = reopen(check, args.source_seed, prefix, clone, snapshot['image_sha256'], old_count)
        forward, undo = transition.change_masks(old, area, old_bits, new_bits)
        journal = args.undo_journal or work / 'rollback.bin'
        journal_sha = transition.save_undo(journal, old, old_meta, undo)
        transition.publish(prefix, clone, new_meta, transition.pages(area, forward))
        converted = reopen(check, args.target_seed, prefix, clone, target['page_area_sha256'], new_count)
        transition.rollback(journal, journal_sha, prefix, clone)
        recovered = reopen(check, args.source_seed, prefix, clone, initial, old_count)
        result = dict(source_run=snapshot['run'], volume_uuid=target['volume_uuid'], initial_sha256=initial,
                      converted_sha256=converted, rollback_sha256=recovered, bytes_per_reopen=SIZE,
                      source_present_pages=old_count, target_present_pages=new_count,
                      forward_pages=sum(b.bit_count() for b in forward), rollback_pages=sum(b.bit_count() for b in undo),
                      forward_bitmap_sha256=hashlib.sha256(forward).hexdigest(), rollback_bitmap_sha256=hashlib.sha256(undo).hexdigest(),
                      source_metadata_sha256=hashlib.sha256(old_meta).hexdigest(), target_metadata_sha256=digest(target_prefix),
                      source_seed_sha256=digest(args.source_seed), target_seed_sha256=target['seed_sha256'],
                      undo_journal_bytes=journal.stat().st_size, undo_journal_sha256=journal_sha,
                      board_device_access=False, crash_atomicity_tested=False)
        if args.check_restarts:
            from store_restart_checks import exercise
            result['process_interruptions'] = exercise(reopen, check, prefix, clone, args.source_seed, args.target_seed,
                                                       old_meta, new_meta, initial, converted, area, forward, undo,
                                                       journal, journal_sha)
        with out.open('x') as stream:
            json.dump(result, stream, indent=2)
            stream.write('\n')
    print(json.dumps(result))


if __name__ == '__main__':
    main()
