#!/usr/bin/env python3
"""Reconstruct the selected K80 Data volume from its dedicated overlay after verified Recovery."""

import argparse
from bisect import bisect_right
import ctypes
import hashlib
import json
import os
from pathlib import Path
import runpy
import shutil
import time

HERE = Path(__file__).resolve().parent
FORMAT = runpy.run_path(str(HERE / 'data_snapshot_format.py'))
PAGE = 4096
ZERO = bytes(1 << 20)
CLONE_RESERVE = 64 << 20
CLONE_MIN_AVAILABLE = CLONE_RESERVE + (128 << 20)


def prior_image(receipt, length, binding, record=None):
    if record is None:
        record = json.loads(receipt.read_text())
    source = FORMAT['checked_image'](receipt, record, length)
    if FORMAT['apfs_identity'](record.get('retained_apfs')) != binding:
        raise ValueError('Continuity snapshot belongs to a different volume or seed')
    with source.open('rb') as stream:
        if hashlib.file_digest(stream, 'sha256').hexdigest() != record['image_sha256']:
            raise ValueError('Prior Data snapshot content differs')
    return source


def clone_image(source, target):
    # Require a real filesystem clone. A full-copy fallback can exhaust the shared workspace.
    clone = ctypes.CDLL(None, use_errno=True).clonefile
    clone.argtypes = (ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int)
    clone.restype = ctypes.c_int
    if clone(os.fsencode(source), os.fsencode(target), 0):
        code = ctypes.get_errno()
        raise OSError(code, os.strerror(code), target)
    target.chmod(0o600)


class SnapshotClone:
    """Reconstruct seed gaps and live extents, writing only changed pages."""

    def __init__(self, stream, length, extents, directory):
        self.stream = stream
        self.length = length
        self.extents = extents
        self.starts = [offset for offset, _ in extents]
        self.position = 0
        self.written = 0
        self.available = shutil.disk_usage(directory).free - CLONE_RESERVE

    def fileno(self):
        return self.stream.fileno()

    def write(self, data):
        position = self.position
        if len(data) % PAGE or position + len(data) > self.length:
            raise ValueError('Expected a page-aligned Data snapshot extent')
        fd = self.fileno()
        current = os.pread(fd, len(data), position)
        if len(current) != len(data):
            raise ValueError('Short read from local Data snapshot clone')
        if current != data:
            for i in range(0, len(data), PAGE):
                page = data[i:i + PAGE]
                if current[i:i + PAGE] == page:
                    continue
                if self.written + PAGE > self.available:
                    raise ValueError('Insufficient local space for changed Data pages')
                if os.pwrite(fd, page, position + i) != PAGE:
                    raise ValueError('Short write to local Data snapshot clone')
                self.written += PAGE
        self.position += len(data)

    def seek(self, offset):
        if not self.position <= offset <= self.length or offset % PAGE:
            raise ValueError('Expected ordered Data snapshot extents')
        index = max(0, bisect_right(self.starts, self.position) - 1)
        for i in range(index, len(self.extents)):
            start, data = self.extents[i]
            if start >= offset:
                break
            if start + len(data) <= self.position:
                continue
            self.write_zeros(start)
            end = min(offset, start + len(data))
            while self.position < end:
                begin = self.position - start
                self.write(data[begin:begin + min(len(ZERO), end - self.position)])
        self.write_zeros(offset)

    def write_zeros(self, end):
        while self.position < end:
            self.write(ZERO[:min(len(ZERO), end - self.position)])

    def flush(self):
        self.seek(self.length)
        self.stream.flush()


def reconstruct(io, save_overlay, header, image, length, extents, limit, previous=None):
    if previous is None:
        stream = os.fdopen(os.open(image, os.O_RDWR | os.O_CREAT | os.O_EXCL, 0o600), 'w+b')
    else:
        clone_image(previous, image)
        stream = image.open('r+b')
    try:
        with stream:
            if previous is None:
                stream.truncate(length)
                for offset, extent in extents:
                    stream.seek(offset)
                    stream.write(extent)
                return save_overlay(io, header, stream, used_limit=limit)
            output = SnapshotClone(stream, length, extents, image.parent)
            proof = save_overlay(io, header, output, used_limit=limit)
            proof['local_clone_changed_bytes'] = output.written
            return proof
    except BaseException:
        image.unlink()
        raise


def read_store_metadata(io, recovery, header, proof):
    blocks = 1 + recovery['BITMAP_BLOCKS']
    data = io.read(recovery['DEVICE'], recovery['FIRST'], blocks)
    bitmap = data[PAGE:]
    if (len(data) != blocks * PAGE or data[:PAGE] != header or
            hashlib.sha256(bitmap).hexdigest() != proof['bitmap_sha256'] or
            sum(byte.bit_count() for byte in bitmap) != proof['page_count']):
        raise ValueError('Store header or bitmap differs from the recovered snapshot')
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--scope', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--max-present-pages', type=int, default=262144,
                        help='maximum number of populated 4 KiB overlay pages to capture')
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--metadata-for', type=Path,
                      help='recover just the store header and bitmap for an existing snapshot from this run')
    mode.add_argument('--clone-continuity-snapshot', action='store_true',
                        help='reuse unchanged host blocks from the archived preceding Data snapshot')
    args = parser.parse_args()
    if not 0 < args.max_present_pages <= 1048576:
        parser.error('--max-present-pages must fit the fixed 4 GiB overlay')
    scope = args.scope.resolve(strict=True)
    bundle = json.loads((scope / 'live-bundle.json').read_text())
    pins = bundle['pins']
    trial = json.loads((scope / 'trial/run.json').read_text())
    claim = json.loads((scope / 'trial/one-shot.claim.json').read_text())
    if (trial['scope'] != bundle['scope'] or claim['scope'] != bundle['scope']
            or trial['boot_attempts'] != 1 or not trial['status'].startswith('recovered-')
            or trial['recovery_observed_seconds'] > bundle['timeout_seconds']
            or claim['boot_sha256'] != pins['boot']['sha256']
            or (bundle['serial'], bundle['product'], bundle['adb_server_port']) != ('92988a43', 'zorn', 5037)):
        raise ValueError('Snapshot requires the exact recovered one-shot trial')

    def pinned(role):
        row = pins[role]
        source, archive = Path(row['path']), Path(row['archive'])
        for path in (source, archive):
            with path.open('rb') as stream:
                if path.resolve() != path or hashlib.file_digest(stream, 'sha256').hexdigest() != row['sha256']:
                    raise ValueError('Changed scope input: ' + role)
        return source

    launcher = pinned('entry')
    if launcher != scope / 'start.py':
        raise ValueError('Snapshot must use the fixed trial entry')
    api = runpy.run_path(str(launcher))
    current = api['load'](api['CURRENT'])
    api['assert_idle'](current)
    if current['gpu_discovery'].get('latest_installed_root_boot_trial') != str(scope / 'trial/run.json'):
        raise ValueError('A later device run superseded this snapshot scope')
    api['host_owner']()
    io = api['Transport'](adb_server_port=5037)
    io.adb = str(pinned('adb_binary'))
    io.deadline = time.monotonic() + 540
    api['require_existing_adb'](io)
    capture = runpy.run_path(str(pinned('inspect-ios26-gpt-storage.py')))['capture_recovery_inputs']
    reference = pinned('reference_primary_GPT').read_bytes()
    descriptor = api['load'](pinned('storage_descriptor'))
    recovery = runpy.run_path(str(pinned('data_helper')))
    packed = runpy.run_path(str(HERE.parents[3] / 'UniXNU/drivers/DarwinBoot/Test/packed_ramdisk.py'))
    length, extents = packed['regions'](pinned('data_seed').read_bytes())
    header = pinned('data_header26').read_bytes()
    seed_identity = packed['seed_identity'](length, extents)
    recovery['verify_header'](header, seed_identity)
    link = json.loads(pinned('link_receipt').read_text())
    binding = FORMAT['apfs_identity'](link.get('retained_apfs'))
    if (link['write_seed']['sha256'] != pins['data_seed']['sha256'] or
            binding and binding['seed_identity'] != seed_identity):
        raise ValueError('Snapshot seed differs from the linked Data provider')

    out = args.out.resolve()
    minimum = CLONE_MIN_AVAILABLE if args.clone_continuity_snapshot else max(2 << 30, args.max_present_pages * PAGE)
    if not args.metadata_for and shutil.disk_usage(out.parent).free < minimum:
        raise ValueError('Insufficient local space for the bounded Data snapshot')
    out.mkdir(mode=0o700)
    before_dir = out / 'before'
    before_dir.mkdir()
    before = capture(io, reference, descriptor, before_dir)
    recovery['ordered_window'](before)
    protection = api['protected_recovery'](io, pins, bundle['accepted_recovery'])
    fences = recovery['adjacent'](io)

    if args.metadata_for:
        receipt = args.metadata_for.resolve(strict=True)
        receipt_bytes = receipt.read_bytes()
        proof = json.loads(receipt_bytes)
        if not proof['read_only_on_device'] or proof['run'] != trial['scope']:
            raise ValueError('Existing snapshot is not from this recovered trial')
        prior_image(receipt, length, binding, proof)
    else:
        image = out / FORMAT['snapshot_name'](binding)
        previous = None
        if args.clone_continuity_snapshot:
            if 'converted_data_expected' in pins:
                converted = runpy.run_path(str(HERE.parent / 'ios26-apfs-volume/converted_store.py'))
                previous = converted['baseline_image'](json.loads(pinned('converted_data_expected').read_text()),
                                                       binding, api['load'](scope / 'data-continuity.json'))
            else:
                previous = prior_image(pinned('continuity_snapshot'), length, binding)
        proof = reconstruct(io, recovery['save_overlay'], header, image, length, extents,
                            args.max_present_pages, previous)
        if previous and 'converted_data_expected' in pins:
            proof['local_clone_conversion_sha256'] = pins['converted_data_expected']['sha256']
        elif previous:
            proof['local_clone_source_sha256'] = pins['continuity_snapshot']['sha256']
        if binding:
            proof['retained_apfs'] = binding
    metadata = read_store_metadata(io, recovery, header, proof)
    after_dir = out / 'after'
    after_dir.mkdir()
    after = capture(io, reference, descriptor, after_dir)
    recovery['ordered_window'](after)
    if (after['iOS_partition'] != before['iOS_partition']
            or after['recovery_identity'] != before['recovery_identity']
            or api['protected_recovery'](io, pins, bundle['accepted_recovery']) != protection
            or recovery['adjacent'](io) != fences or api['load'](api['CURRENT']) != current):
        raise ValueError('Recovery state or protected storage changed during snapshot capture')
    path = out / 'header-and-bitmap.bin'
    with os.fdopen(os.open(path, os.O_WRONLY | os.O_EXCL | os.O_CREAT, 0o400), 'wb') as stream:
        stream.write(metadata)
        stream.flush()
        os.fsync(stream.fileno())
    record = dict(path=str(path), sha256=hashlib.sha256(metadata).hexdigest())
    if args.metadata_for:
        api['save'](out / 'metadata.json', dict(run=trial['scope'], store_metadata=record,
                    snapshot=str(receipt), snapshot_sha256=hashlib.sha256(receipt_bytes).hexdigest(),
                    bitmap_sha256=proof['bitmap_sha256'], page_count=proof['page_count'],
                    recovery=after['recovery_identity'], read_only_on_device=True), True)
        return
    proof['store_metadata'] = record
    FORMAT['check_superblock'](image, binding, length)
    with image.open('rb') as raw:
        image_sha = hashlib.file_digest(raw, 'sha256').hexdigest()
    image.chmod(0o400)
    proof.update(image_sha256=image_sha, read_only_on_device=True, image=str(image), image_bytes=image.stat().st_size,
                 run=trial['scope'], recovery=after['recovery_identity'], proof_state=FORMAT['snapshot_state'](binding))
    api['save'](out / 'snapshot.json', proof, True)
    print(json.dumps(proof, indent=2))


if __name__ == '__main__':
    main()
