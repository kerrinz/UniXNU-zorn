#!/usr/bin/env python3
"""Validate the complete boot-bound native stdout/stderr CDC packet."""
import argparse
import base64
import hashlib
import json
from pathlib import Path
import re


def decode_legacy(data, tag):
    if not re.fullmatch('[0-9a-f]{32}', tag):
        raise ValueError('Invalid boot identity')
    headers = list(re.finditer(rb'K80 NBOOT26 (\d+) ([0-9a-f]{32})\r\n', data))
    if len(headers) != 1 or headers[0][2].decode() != tag:
        raise ValueError('Missing, duplicate or wrong-boot output packet')
    start = headers[0]
    slot = int(start[1])
    end = re.search(rb'K80 NEND26 (\d+) (\d+) ([0-9a-f]{8})\r\n', data[start.end():])
    if not end:
        raise ValueError('Incomplete output transmission')
    end_at = start.end() + end.start()
    body = data[start.start():end_at]
    value = 2166136261
    for byte in body:
        value = ((value ^ byte) * 16777619) & 0xffffffff
    if int(end[1]) != slot or int(end[2]) != len(body) or int(end[3], 16) != value:
        raise ValueError('Output length, transfer slot or checksum mismatch')
    actors = {}
    names = {1: 'usermanagerd', 2: 'keybagd'}
    keys = ('calls', 'consumed', 'copied', 'evicted', 'used', 'fd_mask', 'invalid_layout',
            'copy_errors', 'write_errors', 'last_errno', 'lock_drops')
    lines = body.split(b'\r\n')[1:-1]
    dim = None
    if lines and lines[0].startswith(b'K80 DIM10 '):
        dim = lines.pop(0).decode('ascii')
    if len(lines) != 4:
        raise ValueError('Unexpected packet body')
    for actor in (1, 2):
        meta = re.fullmatch(rb'K80 NOUT26 (\d+) ([12]) ([01])' + rb' ([0-9a-f]+)' * 11,
                            lines[(actor - 1) * 2])
        payload = re.fullmatch(rb'K80 NDATA26 (\d+) ([12]) ([A-Za-z0-9+/=]*)',
                               lines[(actor - 1) * 2 + 1])
        if (not meta or not payload or int(meta[1]) != slot or int(payload[1]) != slot
                or int(meta[2]) != actor or int(payload[2]) != actor):
            raise ValueError('Invalid actor frame')
        item = dict(zip(keys, (int(x, 16) for x in meta.groups()[3:])))
        raw = base64.b64decode(payload[3], validate=True)
        if len(raw) != item['used'] or len(raw) > 512:
            raise ValueError('Actor sample length mismatch')
        item.update(busy=bool(int(meta[3])), bytes_hex=raw.hex(),
                    text=raw.decode('utf-8', errors='replace'), sha256=hashlib.sha256(raw).hexdigest())
        item['sample_loss'] = bool(item['busy'] or any(item[k] for k in
            ('evicted', 'invalid_layout', 'copy_errors', 'lock_drops')))
        actors[names[actor]] = item
    return dict(boot_tag=tag, slot=slot, complete=True, dim10=dim, actors=actors,
                packet_bytes=start.end() + end.end() - start.start(),
                caveat='Bounded post-write memory sample; not proof that the actor ran when no writes are observed.')


def decode(data, tag):
    if b'K80 NBOOT26B ' not in data:
        return decode_legacy(data, tag)
    if not re.fullmatch('[0-9a-f]{32}', tag) or b'K80 NBOOT26 ' in data:
        raise ValueError('Invalid or mixed boot identity')
    headers = list(re.finditer(rb'K80 NBOOT26B (\d+) ([0-9a-f]{32}) ([01])\r\n', data))
    if len(headers) != 2 or [int(h[3]) for h in headers] != [0, 1]:
        raise ValueError('Missing, duplicate or reordered output fragment')
    slots = [int(h[1]) for h in headers]
    if slots[1] != slots[0] + 1 or any(h[2].decode() != tag for h in headers):
        raise ValueError('Wrong boot or nonconsecutive fragment slots')
    keys = ('calls', 'consumed', 'copied', 'evicted', 'used', 'fd_mask', 'invalid_layout',
            'copy_errors', 'write_errors', 'last_errno', 'lock_drops')
    actors, payloads, brightness = {}, {1: bytearray(), 2: bytearray()}, []
    packet_bytes = 0
    for part, start in enumerate(headers):
        end = re.search(rb'K80 NEND26B (\d+) (\d+) ([0-9a-f]{8})\r\n', data[start.end():])
        if not end:
            raise ValueError('Incomplete fragment transmission')
        body = data[start.start():start.end() + end.start()]
        value = 2166136261
        for byte in body:
            value = ((value ^ byte) * 16777619) & 0xffffffff
        size = start.end() + end.end() - start.start()
        if (int(end[1]) != slots[part] or int(end[2]) != len(body) or int(end[3], 16) != value
                or size >= 3072):
            raise ValueError('Fragment length, slot or checksum mismatch')
        packet_bytes += size
        lines = body.split(b'\r\n')[1:-1]
        brightness.append(lines.pop(0).decode('ascii') if lines and lines[0].startswith(b'K80 DIM10 ') else None)
        if len(lines) != 4:
            raise ValueError('Unexpected fragment body')
        for actor, limit, chunk in ((1, 512, 256), (2, 3072, 1536)):
            meta = re.fullmatch(rb'K80 NOUT26 (\d+) ([12]) ([01])' + rb' ([0-9a-f]+)' * 11,
                                lines[(actor - 1) * 2])
            payload = re.fullmatch(rb'K80 NDATA26B (\d+) ([12]) (\d+) ([A-Za-z0-9+/=]*)',
                                   lines[(actor - 1) * 2 + 1])
            if (not meta or not payload or int(meta[1]) != slots[part] or int(payload[1]) != slots[part]
                    or int(meta[2]) != actor or int(payload[2]) != actor):
                raise ValueError('Invalid fragment actor')
            item = dict(zip(keys, (int(x, 16) for x in meta.groups()[3:])))
            item['busy'] = bool(int(meta[3]))
            raw = base64.b64decode(payload[4], validate=True)
            offset = min(part * chunk, item['used'])
            if (item['used'] > limit or int(payload[3]) != offset or len(payloads[actor]) != offset
                    or len(raw) != min(chunk, item['used'] - offset)):
                raise ValueError('Fragment range or actor length mismatch')
            if part and item != actors[actor]:
                raise ValueError('Mixed actor snapshot generations')
            actors[actor] = item
            payloads[actor].extend(raw)
    if brightness[0] != brightness[1]:
        raise ValueError('Brightness differs between frozen fragments')
    result = {}
    for actor, name in ((1, 'usermanagerd'), (2, 'keybagd')):
        item, raw = actors[actor], bytes(payloads[actor])
        if len(raw) != item['used']:
            raise ValueError('Incomplete actor sample')
        item.update(bytes_hex=raw.hex(), text=raw.decode('utf-8', errors='replace'),
                    sha256=hashlib.sha256(raw).hexdigest())
        item['sample_loss'] = bool(item['busy'] or any(item[k] for k in
            ('evicted', 'invalid_layout', 'copy_errors', 'lock_drops')))
        result[name] = item
    return dict(boot_tag=tag, slots=slots, protocol='NBOOT26B', complete=True,
                dim10=brightness[0], actors=result, packet_bytes=packet_bytes,
                caveat='Bounded post-write memory samples frozen once; absence does not prove a service did not run.')


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('raw', type=Path)
    p.add_argument('--boot-tag', required=True)
    p.add_argument('--out', type=Path, required=True)
    a = p.parse_args()
    d = decode(a.raw.read_bytes(), a.boot_tag)
    d['source'] = dict(path=str(a.raw.resolve()), sha256=hashlib.sha256(a.raw.read_bytes()).hexdigest())
    with a.out.open('x') as f:
        f.write(json.dumps(d, indent=2) + '\n')
    print(json.dumps(d, indent=2))


if __name__ == '__main__':
    main()
