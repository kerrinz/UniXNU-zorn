#!/usr/bin/env python3
"""Prepare and replay a split UniXNU Data store over a retained K80 APFS image."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile

PAGE = 4096
CHUNK = 1 << 20
SIZE = 4 << 30
RAMBLOCK = '25c57e0e9b68bf452dd1986914525edc9d2320bc'
HEADERS = ('SeedDisk.h', 'SparseDisk.h', 'PersistOverlay.h', 'DirectDisk.h')


def digest(path):
    with path.open('rb') as source:
        return hashlib.file_digest(source, 'sha256').hexdigest()


def image(path):
    if not path.is_file() or path.is_symlink() or path.stat().st_size != SIZE:
        raise ValueError(f'Expected a regular 4 GiB image: {path}')
    return path


def build_reader(ram, check):
    for name in HEADERS:
        expected = subprocess.check_output(['git', '-C', ram, 'show', RAMBLOCK + ':' + name])
        if (ram / name).read_bytes() != expected:
            raise ValueError(f'RamBlock source mismatch: {name}')
    subprocess.run(['clang++', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror',
                    '-Wno-deprecated-declarations', '-I', ram,
                    Path(__file__).with_name('check-retained-store.cpp'), '-o', check], check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--seed-report', required=True, type=Path)
    parser.add_argument('--retained-export', required=True, type=Path)
    parser.add_argument('--ramblock', required=True, type=Path)
    parser.add_argument('--out', required=True, type=Path)
    args = parser.parse_args()
    out = args.out.absolute()
    if os.path.lexists(out):
        raise FileExistsError(out)
    seed = json.loads(args.seed_report.read_text())
    exported = json.loads(args.retained_export.read_text())
    if (seed['volume_uuid'] != exported['volume_uuid'] or not seed['skipsetup'] or
            seed['packed']['bytes'] != SIZE or exported['candidate']['bytes'] != SIZE):
        raise ValueError('Seed and retained APFS export must describe the same K80 installation')
    files = args.seed_report.resolve().parent
    initial = image(files / 'initial-apfs.raw')
    retained = image(Path(exported['candidate']['path']))
    packed = files / 'data.dbr'
    header = files / 'new-store-header.bin'
    if (header.stat().st_size != PAGE or digest(header) != seed['new_store_header_sha256'] or
            not packed.is_file() or packed.stat().st_size != seed['packed']['encoded_bytes'] or
            digest(packed) != seed['packed']['encoded_sha256']):
        raise ValueError('Initial seed or header differs from its receipt')
    ram = args.ramblock.resolve(strict=True)

    bitmap = bytearray(SIZE // PAGE // 8)
    base_hash = hashlib.sha256()
    saved_hash = hashlib.sha256()
    with initial.open('rb') as baseline, retained.open('rb') as target:
        for offset in range(0, SIZE, CHUNK):
            before, after = baseline.read(CHUNK), target.read(CHUNK)
            if len(before) != CHUNK or len(after) != CHUNK:
                raise ValueError('Short Data image read')
            base_hash.update(before)
            saved_hash.update(after)
            if before == after:
                continue
            for start in range(0, CHUNK, PAGE):
                if before[start:start + PAGE] != after[start:start + PAGE]:
                    index = (offset + start) // PAGE
                    bitmap[index // 8] |= 1 << (index % 8)
    expected = saved_hash.hexdigest()
    if base_hash.hexdigest() != seed['raw_sha256'] or expected != exported['candidate']['sha256']:
        raise ValueError('Data image differs from its receipt')
    changed = sum(byte.bit_count() for byte in bitmap)
    with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
        staging = Path(tmp) / 'store'
        staging.mkdir()
        metadata = staging / 'header-and-bitmap.bin'
        metadata.write_bytes(header.read_bytes() + bitmap)
        check = staging / 'check-retained-store'
        build_reader(ram, check)
        replay = subprocess.check_output([check, packed, metadata, retained], text=True).split()
        if replay != [expected, str(changed)]:
            raise ValueError('Cold reopen via NativeRamBlock did not reproduce the retained image')
        result = dict(volume_uuid=seed['volume_uuid'], seed_sha256=seed['packed']['encoded_sha256'],
                      seed_identity=seed['seed_identity_from_RamBlock'],
                      metadata_sha256=digest(metadata), metadata_bytes=metadata.stat().st_size,
                      page_area=str(retained.resolve()), page_area_sha256=expected, page_area_bytes=SIZE,
                      retained_pages=changed, seed_pages=SIZE // PAGE - changed,
                      reopened_bytes=SIZE, reopened_sha256=replay[0], ramblock_commit=RAMBLOCK,
                      layout=['header-and-bitmap.bin', str(retained.resolve())],
                      device_access=False)
        (staging / 'store.json').write_text(json.dumps(result, indent=2) + '\n')
        staging.rename(out)
    print(f'RamBlock reopened {SIZE} bytes, {changed} retained pages, sha256 {expected}')


if __name__ == '__main__':
    main()
