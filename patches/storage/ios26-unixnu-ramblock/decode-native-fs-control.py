#!/usr/bin/env python3
"""Decode two boot-bound fsctl result fragments; never interpret control payloads."""
import argparse
import hashlib
import json
from pathlib import Path
import re


def decode(raw, tag):
    if not re.fullmatch('[0-9a-f]{32}', tag):
        raise ValueError('Invalid boot identity')
    headers = list(re.finditer(rb'K80 FSC26 (\d+) ([0-9a-f]{32}) ([01])\r\n', raw))
    if len(headers) != 2 or [int(h[3]) for h in headers] != [0, 1]:
        raise ValueError('Missing, duplicate or reordered fragments')
    slots = [int(h[1]) for h in headers]
    if slots[1] != slots[0] + 1 or any(h[2].decode() != tag for h in headers):
        raise ValueError('Wrong boot or transfer sequence')
    metadata, records, dims, sizes = {}, {1: [], 2: []}, [], []
    for part, h in enumerate(headers):
        end = re.search(rb'K80 FCEND26 (\d+) (\d+) ([0-9a-f]{8})\r\n', raw[h.end():])
        if not end:
            raise ValueError('Incomplete fragment')
        stop = h.end() + end.end()
        if part == 0 and stop > headers[1].start():
            raise ValueError('Overlapping fragments')
        body = raw[h.start():h.end() + end.start()]
        checksum = 2166136261
        for byte in body:
            checksum = ((checksum ^ byte) * 16777619) & 0xffffffff
        if (int(end[1]) != slots[part] or int(end[2]) != len(body)
                or int(end[3], 16) != checksum or stop - h.start() >= 3072):
            raise ValueError('Length, slot or checksum differs')
        sizes.append(stop - h.start())
        lines = body.split(b'\r\n')[1:-1]
        dims.append(lines.pop(0).decode('ascii') if lines and lines[0].startswith(b'K80 DIM10 ') else None)
        for actor in (1, 2):
            meta = re.fullmatch(rb'K80 FCMETA26 (\d+) ([12]) ([01]) ([0-9a-f]+) ([0-9a-f]+) ([0-9a-f]+) (\d+)',
                                lines.pop(0) if lines else b'')
            if not meta or int(meta[1]) != slots[part] or int(meta[2]) != actor:
                raise ValueError('Missing actor metadata')
            item = dict(busy=bool(int(meta[3])), drops=int(meta[4], 16), calls=int(meta[5], 16),
                        overflow=int(meta[6], 16), used=int(meta[7]))
            if item['used'] > 16 or item['overflow'] > item['calls'] or (part and metadata[actor] != item):
                raise ValueError('Invalid or mixed snapshot metadata')
            metadata[actor] = item
            for index in range(part * 8, min((part + 1) * 8, item['used'])):
                e = re.fullmatch(rb'K80 FCALL26 (\d+) ([12]) (\d+) ([0-9a-f]+) (-?\d+) ([0-3]) ([0-3]) ([0-9a-f]{8}) ([0-9a-f]+)',
                                 lines.pop(0) if lines else b'')
                if not e or tuple(map(int, e.groups()[:3])) != (slots[part], actor, index) or not int(e[9], 16):
                    raise ValueError('Invalid record order or count')
                records[actor].append(dict(command=int(e[4], 16), errno=int(e[5]),
                    type=('none', 'hfs', 'apfs', 'other')[int(e[6])],
                    mount=('none', '/', '/private/var', 'other')[int(e[7])],
                    flags=int(e[8], 16), count=int(e[9], 16)))
            if lines and lines[0].startswith(b'K80 FCALL26 '):
                raise ValueError('Extra record')
        if lines:
            raise ValueError('Unexpected fragment content')
    if dims[0] != dims[1]:
        raise ValueError('Mixed brightness receipts')
    actors = {}
    for actor, name in ((1, 'usermanagerd'), (2, 'keybagd')):
        item = metadata[actor]
        if len(records[actor]) != item['used'] or sum(e['count'] for e in records[actor]) + item['overflow'] != item['calls']:
            raise ValueError('Incomplete record accounting')
        item.update(records=records[actor], sample_loss=bool(item['busy'] or item['drops'] or item['overflow']))
        actors[name] = item
    return dict(boot_tag=tag, protocol='FSC26', complete=True, slots=slots, packet_bytes=sizes,
                dim10=dims[0], actors=actors,
                scope='fsctl_internal results only; excludes lookup/MAC failures before entry and fcntl/ioctl; no control payload captured')


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('raw', type=Path)
    p.add_argument('--boot-tag', required=True)
    p.add_argument('--out', required=True, type=Path)
    a = p.parse_args()
    raw = a.raw.read_bytes()
    result = decode(raw, a.boot_tag)
    result['source'] = dict(path=str(a.raw.resolve()), sha256=hashlib.sha256(raw).hexdigest())
    with a.out.open('x') as f:
        f.write(json.dumps(result, indent=2) + '\n')
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
