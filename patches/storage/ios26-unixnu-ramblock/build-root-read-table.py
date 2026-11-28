"""Build the immutable 64 KiB read hash table for an exact replayed HFSX root."""

import hashlib
import json
from pathlib import Path

GROUP_BYTES = 65536
DIGEST_BYTES = 32


def generate(receipt, output):
    overlay = json.loads(receipt.read_text())
    root = overlay['candidate']
    candidate = Path(root['path'])
    if (overlay['source_verified'] is not True or overlay['root_installed'] is not False
            or overlay['replay_sha256'] != root['sha256']
            or candidate.stat().st_size != root['bytes']
            or not root['bytes'] or root['bytes'] % GROUP_BYTES):
        raise ValueError('Root table requires the exact locally replayed HFSX window')
    root_digest = hashlib.sha256()
    table_digest = hashlib.sha256()
    table = output / 'verified-root-read-table.bin'
    with candidate.open('rb') as image, table.open('xb') as hashes:
        for _ in range(root['bytes'] // GROUP_BYTES):
            group = image.read(GROUP_BYTES)
            if len(group) != GROUP_BYTES:
                raise ValueError('Short effective HFSX image')
            root_digest.update(group)
            digest = hashlib.sha256(group).digest()
            table_digest.update(digest)
            hashes.write(digest)
        if image.read(1) or root_digest.hexdigest() != root['sha256']:
            raise ValueError('Effective HFSX image differs from the verified overlay')
    digest_array = ', '.join(f'0x{byte:02x}' for byte in table_digest.digest())
    with (output / 'ZornVerifiedRootTable26.h').open('x') as header:
        header.write('/* Generated from the exact replayed root image. */\n'
                     'extern "C" const uint8_t zornVerifiedRootTable26[];\n'
                     f'constexpr size_t ZornVerifiedRootTableBytes26 = {table.stat().st_size};\n'
                     f'constexpr uint8_t ZornVerifiedRootTableDigest26[{DIGEST_BYTES}] = {{{digest_array}}};\n')
    with (output / 'ZornVerifiedRootTable26.c').open('x') as source:
        assembly = ('.section __TEXT,__const\n.p2align 4\n'
                    '.globl _zornVerifiedRootTable26\n_zornVerifiedRootTable26:\n'
                    f'.incbin {json.dumps(str(table))}\n')
        source.write(f'__asm__({json.dumps(assembly)});\n')
    return table, table_digest.hexdigest()
