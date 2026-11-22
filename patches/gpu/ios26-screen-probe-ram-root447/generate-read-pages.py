#!/usr/bin/env python3
"""Bind the verified root preimages and replacements into the selected kernel."""

import hashlib
import json
from pathlib import Path
import re


def generate(receipt_path, expected_hash, native_window, output):
    raw_receipt = Path(receipt_path).read_bytes()
    if hashlib.sha256(raw_receipt).hexdigest() != expected_hash:
        raise ValueError('Overlay receipt differs')
    receipt = json.loads(raw_receipt)
    if (not receipt['source_verified'] or not receipt['intended_for_ram_overlay'] or receipt['root_installed']
            or receipt['replay_sha256'] != receipt['candidate']['sha256']):
        raise ValueError('An offline, fully replayed overlay is required')
    size = receipt['bytes_per_page']
    rows = receipt['pages']
    window = Path(native_window).read_text()
    root_sha = re.search(r'ImageSha256\[\] = \{([^}]+)\}', window)
    root_bytes = re.search(r'\bBytes=(\d+)ULL;', window)
    if (size != 4096 or root_sha is None or root_bytes is None
            or bytes(int(x, 16) for x in root_sha[1].split(',')).hex() != receipt['donor']['sha256']
            or int(root_bytes[1]) != receipt['donor']['bytes'] or receipt['donor']['bytes'] != receipt['candidate']['bytes']):
        raise ValueError('Preimage does not match the linked K80 root window')
    payload = receipt['packed_pages']
    if not 0 < len(rows) == receipt['changed_pages'] or payload['bytes'] != len(rows) * size * 2:
        raise ValueError('Overlay record count or length differs')
    with Path(payload['path']).open('rb') as source:
        packed = source.read(payload['bytes'] + 1)
    if len(packed) != payload['bytes'] or hashlib.sha256(packed).hexdigest() != payload['sha256']:
        raise ValueError('Packed overlay differs')
    blocks = [row['image_block'] for row in rows]
    if blocks != sorted(set(blocks)) or blocks[0] < 0 or blocks[-1] >= int(root_bytes[1]) // size:
        raise ValueError('Overlay addresses are not sorted, unique and in the K80 root window')
    for index, row in enumerate(rows):
        offset = index * size * 2
        old, new = packed[offset:offset+size], packed[offset+size:offset+2*size]
        if (offset != row['record_offset'] or old == new
                or hashlib.sha256(old).hexdigest() != row['old_sha256']
                or hashlib.sha256(new).hexdigest() != row['new_sha256']):
            raise ValueError(f"Overlay preimage or replacement differs at block {row['image_block']}")

    with Path(output).open('x') as output:
        output.write('// Generated from the checked v446 root overlay.\nnamespace ZornRootReadOverlay447 {\n')
        output.write(f'constexpr Pages<{len(rows)}> CompiledPages = {{\n    {{\n')
        for index in range(0, len(blocks), 12):
            output.write('        ' + ', '.join(map(str, blocks[index:index+12])) + ',\n')
        output.write('    },\n    {\n')
        for offset in range(0, len(packed), size * 2):
            output.write('        {\n')
            for start in (offset, offset + size):
                output.write('            {\n')
                for i in range(start, start + size, 24):
                    output.write('                ' + ','.join(f'0x{b:02x}' for b in packed[i:min(i+24, start+size)]) + ',\n')
                output.write('            },\n')
            output.write('        },\n')
        output.write('    },\n};\n')
        output.write('static_assert(CompiledPages.within(ZornRootWindow26::Bytes / BlockBytes));\n}\n')
