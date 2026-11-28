#!/usr/bin/env python3
"""Exercise first-header refusal, readback, and the bounded overlay reader without USB."""

import hashlib
from pathlib import Path
import runpy
import tempfile

api = runpy.run_path(str(Path(__file__).with_name('persistent-data-recovery.py')))
BLOCK, FIRST, COUNT, DEVICE = (api[n] for n in ('BLOCK', 'FIRST', 'WINDOW_BLOCKS', 'DEVICE'))


class Recovery:
    def __init__(self, header):
        self.header = header
        self.blocks = {}
        self.write_commands = []
        self.bad_readback = False
        self.dirty = False
        self.remote = None

    def adb_call(self, *args, **kwargs):
        if args[0] == 'push':
            assert Path(args[1]).read_bytes() == self.header
            self.remote = args[2]
        elif args[:2] == ('exec-out', 'cat'):
            assert args[2] == self.remote
            return self.header
        elif args == ('shell', 'sync'):
            pass
        elif self.remote and args == ('shell', f'dd if={self.remote} of={DEVICE} bs=4096 seek={FIRST} count=1 conv=notrunc'):
            self.write_commands.append(args[1])
            self.blocks[FIRST] = self.header if not self.bad_readback else bytes(BLOCK)
        else:
            assert args == ('shell', f'set -o pipefail; dd if={DEVICE} bs=4096 skip={FIRST} count={COUNT} | sha256sum')
            value = hashlib.sha256(b'dirty').hexdigest() if self.dirty else api['BLANK_HASH']
            return f'{COUNT}+0 records in\n{value}  -\n'

    def read(self, path, lba, count):
        assert path == DEVICE or (path, lba, count) == (api['MISC'], 0, 1)
        assert 0 < count <= 65
        return b''.join(self.blocks.get(i, bytes(BLOCK)) for i in range(lba, lba + count))


def save(path, value, exclusive):
    assert exclusive
    with path.open('x') as stream:
        stream.write(str(value))


def expect_failure(call, match):
    try:
        call()
    except ValueError as error:
        assert match in str(error), error
    else:
        raise AssertionError('Expected a closed refusal')


def main():
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('header', type=Path)
    args = parser.parse_args()
    header = args.header.read_bytes()
    seed = header[24:56].hex()
    with tempfile.TemporaryDirectory() as tmp:
        out = Path(tmp)
        io = Recovery(header)
        validate = lambda: {'unchanged': True}
        initialize = lambda: api['initialize'](io, args.header, seed, out, validate, save)
        io.dirty = True
        expect_failure(initialize, 'no longer blank')
        assert not io.write_commands
        io.dirty = False
        io.blocks[FIRST + 1] = b'x' * BLOCK
        expect_failure(initialize, 'preimage changed')
        assert not io.write_commands
        io.blocks.clear()
        initialize()
        expect_failure(initialize, 'already been consumed')
        assert len(io.write_commands) == 1
        assert (out / 'data-header.readback').read_bytes() == header
        assert (out / 'data-header.result.json').is_file()

        bitmap = bytearray(BLOCK)
        pages = [*range(67), api['PAGES'] - 1]
        bitmap[-1] = 0
        for page in pages:
            bb, bit = divmod(page, 8)
            block_index, offset = divmod(bb, BLOCK)
            bitmap_bytes = bitmap if block_index == 0 else bytearray(BLOCK)
            bitmap_bytes[offset] |= 1 << bit
            io.blocks[FIRST + 1 + block_index] = bytes(bitmap_bytes)
            io.blocks[FIRST + 1 + api['BITMAP_BLOCKS'] + page] = bytes([page % 251]) * BLOCK
        target = out / 'overlay'
        with target.open('w+b') as image:
            expect_failure(lambda: api['save_overlay'](io, header, image, len(pages) - 1), 'capture budget')
            receipt = api['save_overlay'](io, header, image, len(pages))
            assert receipt['page_count'] == len(pages)
            for page in (0, 64, 65, 66, pages[-1]):
                image.seek(page * BLOCK)
                assert image.read(BLOCK) == bytes([page % 251]) * BLOCK
        assert api['save_overlay'](io, header, None, len(pages)) == receipt
        clone_type = runpy.run_path(str(Path(__file__).with_name('capture-data-overlay.py')))['SnapshotClone']
        seed_offset = 110 * BLOCK
        stale_offset = 102 * BLOCK
        seed_page = b's' * BLOCK
        with target.open('r+b') as image:
            image.seek(stale_offset)
            image.write(b'x' * BLOCK)
            image.flush()
            clone = clone_type(image, api['PAGES'] * BLOCK, [(seed_offset, seed_page)], out)
            assert api['save_overlay'](io, header, clone, len(pages)) == receipt
            assert clone.written == 2 * BLOCK
            image.seek(stale_offset)
            assert image.read(BLOCK) == bytes(BLOCK)
            image.seek(seed_offset)
            assert image.read(BLOCK) == seed_page
            clone = clone_type(image, api['PAGES'] * BLOCK, [], out)
            clone.available = 0
            expect_failure(lambda: clone.write(seed_page), 'space for changed Data pages')
        io.blocks[FIRST + 1 + api['BITMAP_BLOCKS'] + 65] = bytes(BLOCK)
        changed = api['save_overlay'](io, header, None, len(pages))
        assert changed['bitmap_sha256'] == receipt['bitmap_sha256']
        assert changed['captured_extents_sha256'] != receipt['captured_extents_sha256']
        capture = runpy.run_path(str(Path(__file__).with_name('capture-data-overlay.py')))
        metadata = capture['read_store_metadata'](io, api, header, receipt)
        assert metadata[:BLOCK] == header
        assert hashlib.sha256(metadata[BLOCK:]).hexdigest() == receipt['bitmap_sha256']
        wrong_count = dict(receipt, page_count=receipt['page_count'] + 1)
        expect_failure(lambda: capture['read_store_metadata'](io, api, header, wrong_count), 'bitmap')
        io.blocks[FIRST + 1] = bytes(BLOCK)
        expect_failure(lambda: capture['read_store_metadata'](io, api, header, receipt), 'bitmap')
        assert len(io.write_commands) == 1

        faulty = out / 'fault'
        faulty.mkdir()
        io.blocks.clear()
        io.bad_readback = True
        expect_failure(lambda: api['initialize'](io, args.header, seed, faulty, validate, save), 'readback')
        assert (faulty / 'data-header.claim.json').is_file()
        assert not (faulty / 'data-header.result.json').exists()
    print('PASS blank admission, single header, consumed retry, failed readback, bounded reconstruction and clone')


if __name__ == '__main__':
    main()
