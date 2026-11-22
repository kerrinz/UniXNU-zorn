#!/usr/bin/env python3
"""Recover a full-frame SHOT interleaved with the existing K80 CDC records."""
import struct
import zlib

from inspect_ios26_ft313 import LAYOUTS, PANIC_MAGIC, WIRE_LIMIT
from inspect_ios26_gpu_shot265 import SHOT_MAGIC, split_stream


def separate_shots(raw, tag, schema):
    if len(raw) > WIRE_LIMIT:
        raise ValueError('CDC capture limit exceeded')
    physical_magic, physical_size = LAYOUTS[schema]
    rest = bytearray()
    shots = bytearray()
    offset = 0
    while offset < len(raw):
        tail = raw[offset:]
        if tail.startswith(PANIC_MAGIC):
            rest.extend(tail)
            break
        if tail.startswith(physical_magic):
            rest.extend(tail[:physical_size])
            offset += physical_size
            continue
        if tail.startswith(SHOT_MAGIC) or SHOT_MAGIC.startswith(tail):
            if len(tail) < 48:
                shots.extend(tail)
                break
            size, = struct.unpack_from('<I', tail, 28)
            if not 0 < size <= 3024:
                raise ValueError('Invalid SHOT chunk size')
            shots.extend(tail[:48+size])
            offset += 48+size
            continue
        end = raw.find(b'\r\n', offset)
        if end < 0:
            rest.extend(tail)
            break
        rest.extend(raw[offset:end+2])
        offset = end+2
    residual, pixels, report = split_stream(bytes(shots), tag)
    if residual:
        raise ValueError('Non-SHOT bytes in screenshot stream')
    return bytes(rest), pixels, report


def save_png(destination, payload, report):
    if not report['complete']:
        raise ValueError('Incomplete SHOT')
    width, height, stride = (report[key] for key in ('width', 'height', 'stride'))
    rows = bytearray()
    for y in range(height):
        rows.append(0)
        for x in range(width):
            offset = 16 + stride*y + 4*x
            b, g, r = payload[offset:offset+3]
            rows.extend((r, g, b))

    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind+data))

    with destination.open('xb') as stream:
        stream.write(b'\x89PNG\r\n\x1a\n')
        stream.write(chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0)))
        stream.write(chunk(b'IDAT', zlib.compress(rows)))
        stream.write(chunk(b'IEND', b''))
