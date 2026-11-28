#!/usr/bin/env python3
"""Exercise the production Recovery reader with an offline, committed RamBlock store."""
import argparse
import json
from pathlib import Path
import runpy
import tempfile


def load(path):
    return json.loads(path.read_text())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('transaction_root', type=Path)
    parser.add_argument('out', type=Path)
    parser.add_argument('--inspect', action='store_true', help='mount the reconstructed local image read-only')
    args = parser.parse_args()
    root = args.transaction_root.resolve(strict=True)
    target = args.out.resolve()
    tools = Path(__file__).resolve().parent.parent / 'ios26-unixnu-ramblock'
    capture = runpy.run_path(str(tools / 'capture-data-overlay.py'))
    recovery = runpy.run_path(str(tools / 'persistent-data-recovery.py'))
    verify = runpy.run_path(str(tools / 'verify-data-snapshot.py'))
    persistence = runpy.run_path(str(tools / 'verify-data-persistence.py'))
    compare = persistence['compare_session']
    packed = runpy.run_path(str(tools.parents[3] / 'UniXNU/drivers/DarwinBoot/Test/packed_ramdisk.py'))
    record = load(root / 'store/store.json')
    committed = load(root / 'transaction/committed.json')
    replay = root / 'transaction/replayed'
    written = load(replay / 'result.json')
    binding = capture['FORMAT']['apfs_identity'](record)
    source = Path(record['page_area']).resolve(strict=True)
    image = target / capture['FORMAT']['snapshot_name'](binding)
    digest = verify['digest']
    if args.inspect:
        if (digest(image) != committed['host_written_sha256'] or digest(source) != committed['source_sha256']
                or image.stat().st_mode & 0o222 or image.samefile(source)):
            raise ValueError('Recovery image or retained input changed')
        witness = committed['file'].removeprefix('/')
        with tempfile.TemporaryDirectory(dir=target) as tmp:
            work = Path(tmp)
            with verify['apfs_image'](source, work / 'before', binding, owners=False) as volume:
                before = verify['file_witness'](volume, witness)
            after = verify['inspect_image'](image, work, binding, 'after', witness)
            # Supply a test-only receipt for the host capture. No boot or Recovery claim is used.
            reconstructed = load(target / 'reconstruction.json')
            if reconstructed['device_access'] is not False:
                raise ValueError('Expected a host-only reconstruction')
            sample = dict(reconstructed, run='host-regression', image=str(image), read_only_on_device=True,
                          proof_state=capture['FORMAT']['snapshot_state'](binding))
            proof = dict(after, run=sample['run'], overlay_pages=sample['page_count'],
                         image_sha256=sample['image_sha256'], inspected_image_sha256=sample['image_sha256'],
                         journal_replay_on_local_clone=False)
            observed = persistence['read_witness'](target / 'reconstruction.json', sample, proof, binding,
                                                   work, 'session-file', witness)
            if observed != after['file_witness']:
                raise ValueError('The persistence verifier returned a different APFS session file')
            wrong = dict(binding, volume_uuid='00000000-0000-0000-0000-000000000000')
            try:
                with verify['apfs_image'](image, work / 'wrong-volume', wrong):
                    raise AssertionError('Accepted a different APFS volume UUID')
            except ValueError as error:
                if 'selected read-only APFS volume' not in str(error):
                    raise
        if (before['present'] or after['file_witness']['sha256'] != committed['contents_sha256']
                or after['retained_apfs'] != binding or not after['skipsetup'] or not after['container_id_hashes']):
            raise ValueError('Committed user data or retained setup differs from the mounted image')
        current = after['file_witness']
        compare(before, current, current)
        for records in ((current, current, current), (before, current, before)):
            try:
                compare(*records)
            except ValueError:
                continue
            raise AssertionError('Accepted an inherited or reverted session file')
        result = dict(before=before, after=after, wrong_uuid_rejected=True, device_access=False)
        output = target / 'mount-check.json'
    else:
        target.mkdir(mode=0o700)
        seed = root / 'seed/data.dbr'
        if digest(seed) != record['seed_sha256'] or digest(source) != record['page_area_sha256']:
            raise ValueError('Retained raw volume or encoded seed changed')
        length, extents = packed['regions'](seed.read_bytes())
        if packed['seed_identity'](length, extents) != binding['seed_identity']:
            raise ValueError('Seed identity mismatch')
        metadata = (replay / 'header-and-bitmap.bin').read_bytes()
        header = metadata[:4096]
        recovery['verify_header'](header, binding['seed_identity'])

        with (replay / 'page-area.raw').open('rb') as pages:
            store = runpy.run_path(str(Path(__file__).with_name('converted_store.py')))['LocalStore']
            result = capture['reconstruct'](store(recovery, metadata, pages), recovery['save_overlay'], header, image, length,
                                            extents, written['present_pages'], previous=source)
        image.chmod(0o400)
        capture['FORMAT']['check_superblock'](image, binding, length)
        try:
            capture['FORMAT']['check_superblock'](image, None, length)
            raise AssertionError('Accepted APFS as an HFSX snapshot')
        except ValueError:
            pass
        result.update(image_sha256=digest(image), image_bytes=length, retained_apfs=binding, device_access=False)
        if (result['image_sha256'] != written['reopened_sha256']
                or result['image_sha256'] != committed['host_written_sha256']
                or result['local_clone_changed_bytes'] != written['changed_pages'] * 4096
                or result['page_count'] != written['present_pages']):
            raise ValueError('Recovery reconstruction differs from the committed image')
        output = target / 'reconstruction.json'
    if output.exists():
        if load(output) != result:
            raise ValueError('Reinspection differs from the archived result')
    else:
        with output.open('x') as stream:
            json.dump(result, stream, indent=2)
            stream.write('\n')
    print(json.dumps(result))


if __name__ == '__main__':
    main()
