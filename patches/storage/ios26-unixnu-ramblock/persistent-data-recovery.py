"""Recovery access for the K80 iOS 26 RamBlock overlay on the dedicated unixnu partition."""

import hashlib
from itertools import chain
import os
import re
import struct
import zlib

DEVICE = '/dev/block/by-name/unixnu'
MISC = '/dev/block/by-name/misc'
BLOCK = 4096
PAGES = 1048576
BITMAP_BLOCKS = 32
WINDOW_BLOCKS = 1 + BITMAP_BLOCKS + PAGES
FIRST = 15466496
ABSOLUTE = 62738176
BLANK_HASH = 'e4ebe0ec96793842bd8732a091d04efe4f65f8436324cde4e2d9def3ef2a31e4'


def ordered_window(info):
    partition = info['iOS_partition']
    if (info['verified'] is not True or info['indices']['unixnu'] != 35
            or partition['name'] != 'unixnu' or partition['first_lba'] != 47271680
            or partition['last_lba'] != 64048895
            or not 14680320 < FIRST < FIRST + WINDOW_BLOCKS <= partition['last_lba'] - partition['first_lba'] + 1
            or partition['first_lba'] + FIRST != ABSOLUTE
            or info['fixed_log_absolute_lba'] != 49563392):
        raise ValueError('iOS 26 Data window differs from the verified dedicated partition')


def verify_header(header, seed):
    if (len(header) != BLOCK or header[:8] != b'SHNGDATA'
            or struct.unpack_from('<IIQ', header, 8) != (1, 64, PAGES)
            or header[24:56].hex() != seed
            or struct.unpack_from('<II', header, 56) != (1, zlib.crc32(header[:60]))
            or any(header[64:])):
        raise ValueError('Exact iOS 26 seed header required')


def adjacent(io):
    return (io.read(DEVICE, FIRST - 1, 1), io.read(DEVICE, FIRST + WINDOW_BLOCKS, 1))


def hash_window(io):
    raw = io.adb_call('shell',
        f'set -o pipefail; dd if={DEVICE} bs=4096 skip={FIRST} count={WINDOW_BLOCKS} | sha256sum',
        timeout=420)
    checksums = re.findall(r'^([0-9a-f]{64})\s+-\s*$', raw, re.M)
    if (len(checksums) != 1
            or re.findall(r'^(\d+)\+0 records in$', raw, re.M) != [str(WINDOW_BLOCKS)]):
        raise ValueError('Recovery did not report the full exact overlay read')
    return checksums[0]


def initialize(io, header_path, expected_seed, out, validate_live, save):
    """Perform one exact header write. The caller owns the admitted Recovery scope."""
    claim = out / 'data-header.claim.json'
    if claim.exists():
        raise ValueError('The first-header claim has already been consumed')
    header = header_path.read_bytes()
    verify_header(header, expected_seed)
    before = validate_live()
    bcb = io.read(MISC, 0, 1)
    fences = adjacent(io)
    if hash_window(io) != BLANK_HASH:
        raise ValueError('The entire planned iOS 26 Data window is no longer blank')
    if before != validate_live() or bcb != io.read(MISC, 0, 1) or fences != adjacent(io):
        raise ValueError('Recovery, protected storage, BCB or overlay fences changed')

    remote = '/tmp/zorn-ios26-data-' + hashlib.sha256(header).hexdigest()[:16] + '.bin'
    io.adb_call('push', header_path, remote)
    if io.adb_call('exec-out', 'cat', remote, binary=True) != header:
        raise ValueError('Header staging in Recovery tmpfs differs')
    if (before != validate_live() or bcb != io.read(MISC, 0, 1) or fences != adjacent(io)
            or io.read(DEVICE, FIRST, 1) != bytes(BLOCK)
            or any(io.read(DEVICE, FIRST + 1, BITMAP_BLOCKS))):
        raise ValueError('Recovery protection or overlay preimage changed before the header write')

    save(claim, dict(relative_lba=FIRST, absolute_lba=ABSOLUTE, blocks=1,
                     header_sha256=hashlib.sha256(header).hexdigest(), reusable=False), True)
    # Fixed path and count. The SHA-derived name has no shell metacharacters.
    io.adb_call('shell', f'dd if={remote} of={DEVICE} bs=4096 seek={FIRST} count=1 conv=notrunc')
    io.adb_call('shell', 'sync', timeout=45)
    recovered = io.read(DEVICE, FIRST, 1)
    (out / 'data-header.readback').write_bytes(recovered)
    if (recovered != header or any(io.read(DEVICE, FIRST + 1, BITMAP_BLOCKS))
            or fences != adjacent(io) or bcb != io.read(MISC, 0, 1)
            or before != validate_live()):
        raise ValueError('Header readback, bitmap, neighboring sectors, or protected storage differs')
    save(out / 'data-header.result.json', dict(verified=True, claim=str(claim),
         protected_storage_unchanged=True, bitmap_empty=True), True)


def reset_data(io, old_header_path, header_path, expected_seed, expected, out, validate_live, save):
    """Explicit owner-authorized logical Data reset; never the blank initializer.

    Verify every currently present page against the archived pre-reset snapshot.
    Change only the 33 metadata blocks; old payload pages become unreachable.
    Any exception after the exclusive claim must stop further device operations.
    """
    claim = out / 'data-reset.claim.json'
    if claim.exists():
        raise ValueError('The Data reset claim has already been consumed')
    old = old_header_path.read_bytes()
    verify_header(old, old[24:56].hex())
    header = header_path.read_bytes()
    verify_header(header, expected_seed)
    if old == header:
        raise ValueError('Reset requires a distinct fresh Data seed')
    before = validate_live()
    bcb, fences = io.read(MISC, 0, 1), adjacent(io)
    observed = save_overlay(io, old, None, used_limit=expected['page_count'])
    if any(observed[k] != expected[k] for k in observed):
        raise ValueError('Reset preimage differs from the complete Recovery snapshot')
    bitmap = io.read(DEVICE, FIRST + 1, BITMAP_BLOCKS)
    if hashlib.sha256(bitmap).hexdigest() != expected['bitmap_sha256']:
        raise ValueError('Reset bitmap changed after continuity verification')
    (out / 'data-reset.before.bin').write_bytes(old + bitmap)
    payload = header + bytes(BITMAP_BLOCKS * BLOCK)
    staged = out / 'data-reset.metadata.bin'
    with staged.open('xb') as stream:
        stream.write(payload)
    remote = '/tmp/zorn-ios26-reset-' + hashlib.sha256(payload).hexdigest()[:16] + '.bin'
    io.adb_call('push', staged, remote)
    if io.adb_call('exec-out', 'cat', remote, binary=True) != payload:
        raise ValueError('Reset metadata staging in Recovery tmpfs differs')
    if (before != validate_live() or bcb != io.read(MISC, 0, 1) or fences != adjacent(io)
            or io.read(DEVICE, FIRST, 1 + BITMAP_BLOCKS) != old + bitmap):
        raise ValueError('Reset protection or exact metadata preimage changed')
    save(claim, dict(relative_lba=FIRST, absolute_lba=ABSOLUTE, blocks=1 + BITMAP_BLOCKS,
         before_sha256=hashlib.sha256(old + bitmap).hexdigest(),
         after_sha256=hashlib.sha256(payload).hexdigest(), continuity=observed,
         logical_reset=True, secure_erase=False, reusable=False), True)
    io.adb_call('shell', f'dd if={remote} of={DEVICE} bs=4096 seek={FIRST} count={1 + BITMAP_BLOCKS} conv=notrunc')
    io.adb_call('shell', 'sync', timeout=45)
    recovered = io.read(DEVICE, FIRST, 1 + BITMAP_BLOCKS)
    (out / 'data-reset.readback').write_bytes(recovered)
    if (recovered != payload or before != validate_live() or bcb != io.read(MISC, 0, 1)
            or fences != adjacent(io)):
        raise ValueError('Reset readback, BCB, neighbors or protected storage differs')
    save(out / 'data-reset.result.json', dict(verified=True, claim=str(claim),
         protected_storage_unchanged=True, bitmap_empty=True, seed_identity=expected_seed,
         metadata_blocks=1 + BITMAP_BLOCKS, logical_reset=True, secure_erase=False), True)


def save_overlay(io, header, output, used_limit):
    """Hash present pages and optionally reconstruct a clone from the exact sparse seed."""
    bitmap = io.read(DEVICE, FIRST + 1, BITMAP_BLOCKS)
    if len(bitmap) != BITMAP_BLOCKS * BLOCK or io.read(DEVICE, FIRST, 1) != header:
        raise ValueError('Recovery overlay header or bitmap differs')
    count = sum(byte.bit_count() for byte in bitmap)
    if not 0 < count <= used_limit:
        raise ValueError(f'Overlay present-page count {count} is empty or exceeds the capture budget')
    digest = hashlib.sha256()
    indexes = (8 * i + bit for i, byte in enumerate(bitmap) if byte
               for bit in range(8) if byte & (1 << bit))
    start = end = next(indexes)
    for index in chain(indexes, (PAGES + 1,)):
        if index != end + 1 or end - start + 1 == 65:
            size = end - start + 1
            data = io.read(DEVICE, FIRST + 1 + BITMAP_BLOCKS + start, size)
            if len(data) != size * BLOCK:
                raise ValueError('Overlay capture returned a partial extent')
            if output is not None:
                output.seek(start * BLOCK)
                output.write(data)
            digest.update(struct.pack('<QI', start, size))
            digest.update(data)
            start = index
        end = index
    if io.read(DEVICE, FIRST, 1) != header or io.read(DEVICE, FIRST + 1, BITMAP_BLOCKS) != bitmap:
        raise ValueError('Overlay metadata changed during the Recovery capture')
    if output is not None:
        output.flush()
        os.fsync(output.fileno())
    return dict(page_count=count, bitmap_sha256=hashlib.sha256(bitmap).hexdigest(),
                captured_extents_sha256=digest.hexdigest())
