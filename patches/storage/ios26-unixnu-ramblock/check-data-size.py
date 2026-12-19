#!/usr/bin/env python3
"""Exercise persistent Data sizing without any device or disk image."""
import argparse
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile

here = Path(__file__).resolve().parent
data = runpy.run_path(str(here / 'data-size.py'))
parser = data['add_data_size'](argparse.ArgumentParser(description=__doc__))
args = parser.parse_args()
data['validate_size'](parser, args)
gib = args.data_size_gib
header = bytearray(4096)
header[1024:1028] = b'HX\x00\x05'
struct.pack_into('>II', header, 1064, 4096, gib * 262144)
data['validate_seed'](dict(packed=True, bytes=gib << 30), gib, header)
for info in (dict(packed=False, bytes=gib << 30), dict(packed=True, bytes=(5 - gib) << 30)):
    try:
        data['validate_seed'](info, gib, header)
    except ValueError:
        continue
    raise AssertionError('Invalid seed admitted')

struct.pack_into('>I', header, 1068, gib * 262144 - 1)
try:
    data['validate_seed'](dict(packed=True, bytes=gib << 30), gib, header)
except ValueError:
    pass
else:
    raise AssertionError('HFSX size mismatch admitted')

with tempfile.TemporaryDirectory() as tmp:
    root = here.parents[2]
    flags = ['clang++', '-std=c++17', '-I', root.parent / 'UniXNU/drivers/RamBlock',
             '-I', root / 'native/ufs-read', '-I', here.parent / 'ios26-retained-data-ro']
    store = Path(tmp) / 'store'
    codec = Path(tmp) / 'codec'
    subprocess.run([*flags, f'-DZORN_DATA_SIZE_GIB={gib}', here / 'check-writable.cpp', '-o', store], check=True)
    subprocess.run([store], check=True)
    subprocess.run([*flags, here / 'encode-data-header.cpp', '-o', codec], check=True)
    seed = 'ab' * 32
    header = subprocess.check_output([codec, seed, str(gib)])
    assert len(header) == 4096 and header[24:56].hex() == seed
    assert int.from_bytes(header[16:24], 'little') == gib * 262144
    if gib == 4:
        assert header == subprocess.check_output([codec, seed])
