#!/usr/bin/env python3
"""Build a preimage-checked Data overlay for the populated migration experiment."""
import argparse
import hashlib
import json
from pathlib import Path
import struct

PAGE = 4096
CHUNK = 8 << 20
DATA_BYTES = 4 << 30
INDEX = struct.Struct('<I')


def digest(path):
    with path.open('rb') as source:
        return hashlib.file_digest(source, 'sha256').hexdigest()


def records(stream, size):
    last = -1
    while header := stream.read(INDEX.size):
        if len(header) != INDEX.size:
            raise ValueError('Truncated page index')
        index, = INDEX.unpack(header)
        preimage = stream.read(32)
        replacement = stream.read(PAGE)
        if index <= last or index >= size // PAGE or len(preimage) != 32 or len(replacement) != PAGE:
            raise ValueError('Invalid migration page record')
        yield index, preimage, replacement
        last = index


def replay(source, packed, size):
    rebuilt = hashlib.sha256()
    with source.open('rb') as src, packed.open('rb') as delta:
        position = 0
        for index, expected, replacement in records(delta, size):
            offset = index * PAGE
            while position < offset:
                span = src.read(min(CHUNK, offset - position))
                if not span:
                    raise ValueError('Short source')
                rebuilt.update(span)
                position += len(span)
            original = src.read(PAGE)
            if len(original) != PAGE or hashlib.sha256(original).digest() != expected:
                raise ValueError('Original page differs')
            rebuilt.update(replacement)
            position += PAGE
        while tail := src.read(CHUNK):
            rebuilt.update(tail)
            position += len(tail)
        if position != size:
            raise ValueError('Unexpected replay length')
    return rebuilt.hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--control', required=True, type=Path)
    parser.add_argument('--out', required=True, type=Path)
    args = parser.parse_args()
    control = json.loads(args.control.read_text())
    proof_path = Path(control['snapshot']['path'])
    if digest(proof_path) != control['snapshot']['sha256']:
        raise ValueError('Changed snapshot proof')
    proof = json.loads(proof_path.read_text())
    raw = json.loads((proof_path.parent / 'snapshot.json').read_text())
    source, target = Path(raw['image']), Path(control['candidate']['path'])
    if (source != proof_path.parent / 'data26-snapshot.hfsx' or source.samefile(target)
            or raw['run'] != proof['run'] or raw['image_sha256'] != proof['image_sha256']
            or not raw['read_only_on_device'] or not proof['journal_replay_on_local_clone']):
        raise ValueError('Unexpected source snapshot')
    for path in (source, target):
        if path.resolve() != path or path.stat().st_size != DATA_BYTES or path.stat().st_mode & 0o222:
            raise ValueError('Expected an immutable local 4 GiB image')
    args.out.mkdir()
    packed = args.out / 'migration-pages.bin'
    count = 0
    original_hash = hashlib.sha256()
    with source.open('rb') as src, target.open('rb') as dst, packed.open('xb') as delta:
        for offset in range(0, DATA_BYTES, CHUNK):
            old, new = src.read(CHUNK), dst.read(CHUNK)
            if len(old) != CHUNK or len(new) != CHUNK:
                raise ValueError('Image truncated during comparison')
            original_hash.update(old)
            if old == new:
                continue
            for i in range(0, CHUNK, PAGE):
                a, b = old[i:i+PAGE], new[i:i+PAGE]
                if a != b:
                    delta.write(INDEX.pack((offset+i)//PAGE))
                    delta.write(hashlib.sha256(a).digest())
                    delta.write(b)
                    count += 1
    if not count or original_hash.hexdigest() != raw['image_sha256']:
        raise ValueError('Empty delta or invalid source identity')
    rebuilt = replay(source, packed, DATA_BYTES)
    if rebuilt != control['candidate']['sha256']:
        raise ValueError('Replayed Data differs from the verified control')
    receipt = dict(run=raw['run'], base_sha256=original_hash.hexdigest(), replay_sha256=rebuilt,
                   pages=count, packed_sha256=digest(packed), packed_bytes=packed.stat().st_size,
                   record_format='little-endian uint32 page index, 32-byte preimage SHA256, 4096 new bytes')
    (args.out / 'replay.json').write_text(json.dumps(receipt, indent=2)+'\n')
    print(json.dumps(receipt))


if __name__ == '__main__':
    main()
