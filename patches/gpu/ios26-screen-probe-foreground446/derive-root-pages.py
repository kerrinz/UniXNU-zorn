#!/usr/bin/env python3
"""Derive verified read-side overlay pages from two exact offline roots."""

import argparse
import hashlib
import json
from pathlib import Path
import runpy

PAGE = 4096
CHUNK = 8 * 1024**2
ROOT_BYTES = 32 * 1024**3
HERE = Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--composition', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    tools = runpy.run_path(str(HERE.with_name('ios26-screen-probe-window2') / 'build-pair.py'))
    pin, load = (tools[name] for name in ('pin', 'load'))
    result = load(args.composition)
    if not result['passed'] or not result['filesystem_verified'] or result['root_installed']:
        raise ValueError('An exact verified offline composition is required')
    donor, candidate = result['donor'], result['candidate']
    source, target = (Path(reference['path']) for reference in (donor, candidate))
    for path in (source, target):
        if path.resolve() != path or path.stat().st_size != ROOT_BYTES or path.stat().st_mode & 0o222:
            raise ValueError(f'An immutable local 32 GiB image is required: {path}')
    out = args.out.resolve()
    out.mkdir()
    raw = out / 'read-overlay-pages.bin'
    source_hash, target_hash = hashlib.sha256(), hashlib.sha256()
    pages = []
    with source.open('rb') as before, target.open('rb') as after, raw.open('xb') as delta:
        for offset in range(0, ROOT_BYTES, CHUNK):
            a, b = before.read(CHUNK), after.read(CHUNK)
            if len(a) != CHUNK or len(b) != CHUNK:
                raise ValueError('Image length changed during replay')
            source_hash.update(a)
            target_hash.update(b)
            if a == b:
                continue
            for i in range(0, CHUNK, PAGE):
                old, new = a[i:i + PAGE], b[i:i + PAGE]
                if old == new:
                    continue
                pages.append(dict(image_block=(offset+i)//PAGE, record_offset=delta.tell(),
                                  old_sha256=hashlib.sha256(old).hexdigest(), new_sha256=hashlib.sha256(new).hexdigest()))
                delta.write(old)
                delta.write(new)
    if (source_hash.hexdigest(), target_hash.hexdigest()) != (donor['sha256'], candidate['sha256']):
        raise ValueError('Exact root hashes differ')
    if not pages or source.samefile(target):
        raise ValueError('Independent images with real changed pages are required')

    # Replay the packed records on the original stream, checking the preimage
    # and final digest independently of the direct compare above.
    image = hashlib.sha256()
    with source.open('rb') as stream, raw.open('rb') as delta:
        position = 0
        for page in pages:
            offset = page['image_block'] * PAGE
            while position < offset:
                span = stream.read(min(CHUNK, offset - position))
                if not span:
                    raise ValueError('Truncated donor')
                image.update(span)
                position += len(span)
            old, new = delta.read(PAGE), delta.read(PAGE)
            if (stream.read(PAGE) != old or hashlib.sha256(old).hexdigest() != page['old_sha256']
                    or hashlib.sha256(new).hexdigest() != page['new_sha256']):
                raise ValueError('Overlay page or original bytes differ')
            position += PAGE
            image.update(new)
        while tail := stream.read(CHUNK):
            image.update(tail)
        if delta.read(1) or image.hexdigest() != candidate['sha256']:
            raise ValueError('Read-side overlay does not recreate the exact composed image')
    receipt = dict(donor=donor, candidate=candidate, composition=pin(args.composition),
                   packed_pages=pin(raw), bytes_per_page=PAGE, pages=pages,
                   changed_pages=len(pages), replay_sha256=image.hexdigest(),
                   source_verified=True, intended_for_ram_overlay=True,
                   native_read_path_bound=False, root_installed=False, phone_access=False)
    (out / 'read-overlay-receipt.json').write_text(json.dumps(receipt, indent=2) + '\n')
    print(f'{len(pages)} pages verified against both complete images')


if __name__ == '__main__':
    main()
