"""Page transfer and header-last publication for local K80 store rehearsals."""
import hashlib
import json
import os
import stat

PAGE = 4096
PENDING = b'K80PENDING'.ljust(PAGE, b'\xff')


def change_masks(before, after, old_bits, new_bits):
    """Seed-only source pages have unspecified physical contents."""
    if len(old_bits) != len(new_bits):
        raise ValueError('Different store geometry')
    forward, undo = bytearray(len(old_bits)), bytearray(len(old_bits))
    size = len(old_bits) * 8 * PAGE
    with before.open('rb') as old, after.open('rb') as new:
        for at in range(0, size, 1 << 20):
            count = min(1 << 20, size - at)
            source, target = old.read(count), new.read(count)
            if len(source) != count or len(target) != count:
                raise ValueError('Short image read during transition')
            for start in range(0, count, PAGE):
                page = (at + start) // PAGE
                index, bit = divmod(page, 8)
                mask = 1 << bit
                if not new_bits[index] & mask:
                    continue
                visible = old_bits[index] & mask
                if visible and source[start:start + PAGE] == target[start:start + PAGE]:
                    continue
                forward[index] |= mask
                undo[index] |= visible
    return bytes(forward), bytes(undo)


def offsets(bits):
    for index, byte in enumerate(bits):
        while byte:
            bit = byte & -byte
            yield (8 * index + bit.bit_length() - 1) * PAGE
            byte ^= bit


def pages(source, bits):
    with source.open('rb') as stream:
        for offset in offsets(bits):
            page = os.pread(stream.fileno(), PAGE, offset)
            if len(page) != PAGE:
                raise OSError('Short source page')
            yield offset, page


def write_at(fd, offset, data):
    if os.pwrite(fd, data, offset) != len(data):
        raise OSError('Short host-file write')


def publish(prefix, area, metadata, blocks):
    """Publish against private regular files. Keep the volume unavailable until both barriers finish."""
    with prefix.open('r+b', buffering=0) as meta, area.open('r+b', buffering=0) as disk:
        mfd, dfd = meta.fileno(), disk.fileno()
        mstat, dstat = os.fstat(mfd), os.fstat(dfd)
        if (not stat.S_ISREG(mstat.st_mode) or not stat.S_ISREG(dstat.st_mode) or os.path.samestat(mstat, dstat)
                or mstat.st_size != len(metadata) or (len(metadata) - PAGE) * 8 * PAGE != dstat.st_size):
            raise ValueError('Expected independent local files of the selected overlay geometry')
        write_at(mfd, 0, PENDING)
        os.fsync(mfd)
        for offset, data in blocks:
            if len(data) != PAGE or offset % PAGE or not 0 <= offset <= dstat.st_size - PAGE:
                raise ValueError('Page lies outside the selected store')
            write_at(dfd, offset, data)
        os.fsync(dfd)
        write_at(mfd, PAGE, metadata[PAGE:])
        os.fsync(mfd)
        write_at(mfd, 0, metadata[:PAGE])
        os.fsync(mfd)


def save_undo(path, original, metadata, undo):
    """Original header/bitmap, undo bitmap and previous bytes of the selected pages, in page order."""
    if len(undo) != len(metadata) - PAGE or any(u & ~b for u, b in zip(undo, metadata[PAGE:])):
        raise ValueError('Rollback pages must have been visible to the source installation')
    digest = hashlib.sha256()
    with os.fdopen(os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), 'wb') as out:
        def append(data):
            out.write(data)
            digest.update(data)
        append(metadata)
        append(undo)
        for _, data in pages(original, undo):
            append(data)
        out.flush()
        os.fchmod(out.fileno(), 0o400)
        os.fsync(out.fileno())
    receipt = dict(sha256=digest.hexdigest(), source_metadata_sha256=hashlib.sha256(metadata).hexdigest(),
                   source_seed_identity=metadata[24:56].hex(), bytes=path.stat().st_size)
    with path.with_name(path.name + '.json').open('x') as record:
        json.dump(receipt, record, indent=2)
        record.write('\n')
        record.flush()
        os.fsync(record.fileno())
    directory = os.open(path.parent, os.O_RDONLY | os.O_DIRECTORY)
    try:
        os.fsync(directory)
    finally:
        os.close(directory)
    return receipt['sha256']


def rollback(journal, expected_digest, prefix, area):
    # Verify the entire journal before invalidating a potentially usable volume.
    with journal.open('rb') as stream:
        length = prefix.stat().st_size
        if (not stat.S_ISREG(os.fstat(stream.fileno()).st_mode) or length <= PAGE or length % PAGE
                or hashlib.file_digest(stream, 'sha256').hexdigest() != expected_digest):
            raise ValueError('Wrong rollback journal or metadata geometry')
        stream.seek(0)
        metadata = stream.read(length)
        undo = stream.read(length - PAGE)
        count = sum(b.bit_count() for b in undo)
        if (len(undo) != length - PAGE or len(metadata) != length or
                any(u & ~b for u, b in zip(undo, metadata[PAGE:])) or
                os.fstat(stream.fileno()).st_size != length + len(undo) + count * PAGE):
            raise ValueError('Rollback journal does not cover its declared pages')
        publish(prefix, area, metadata, ((offset, stream.read(PAGE)) for offset in offsets(undo)))
