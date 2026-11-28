#!/usr/bin/env python3
"""Exercise the actual logical reset against a sparse Recovery model, without USB."""
import hashlib
import json
from pathlib import Path
import runpy
import struct
import tempfile
import zlib

API = runpy.run_path(str(Path(__file__).with_name('persistent-data-recovery.py')))
B, F, DEVICE, MISC = (API[k] for k in ('BLOCK', 'FIRST', 'DEVICE', 'MISC'))


def header(seed):
    result = bytearray(B)
    result[:60] = struct.pack('<8sIIQ32sI', b'SHNGDATA', 1, 64, API['PAGES'], bytes([seed])*32, 1)
    struct.pack_into('<I', result, 60, zlib.crc32(result[:60]))
    return bytes(result)


class Recovery:
    def __init__(self):
        self.blocks = {F: header(1), F+1: b'\1'+bytes(B-1), F+33: b'X'*B,
                       F-1: b'L'*B, F+API['WINDOW_BLOCKS']: b'R'*B}
        self.bcb = b'B'*B
        self.writes = []
        self.bad_staging = self.change_protection = self.partial_write = False

    def read(self, device, lba, count):
        assert 0 < count <= 65
        if device == MISC:
            assert (lba,count) == (0,1)
            return self.bcb
        assert device == DEVICE
        return b''.join(self.blocks.get(i, bytes(B)) for i in range(lba,lba+count))

    def adb_call(self, *args, **kwargs):
        if args[0] == 'push':
            self.payload = Path(args[1]).read_bytes(); self.remote = args[2]
            if self.change_protection: self.bcb = bytes(B)
        elif args[:2] == ('exec-out','cat'):
            assert args[2] == self.remote
            return b'bad' if self.bad_staging else self.payload
        elif args == ('shell','sync'): pass
        else:
            assert args == ('shell',f'dd if={self.remote} of={DEVICE} bs=4096 seek={F} count=33 conv=notrunc')
            self.writes.append(args)
            for i in range(1 if self.partial_write else 33): self.blocks[F+i] = self.payload[i*B:(i+1)*B]


def save(path, value, exclusive):
    assert exclusive
    with path.open('x') as stream: json.dump(value,stream)


def main():
    with tempfile.TemporaryDirectory() as d:
        root = Path(d); old = root/'old'; new = root/'new'
        old.write_bytes(header(1)); new.write_bytes(header(2))
        baseline = Recovery()
        expected = API['save_overlay'](baseline, header(1), None, 1)
        for case in ('changed_page','changed_bitmap','changed_header','staging','bcb','partial','success'):
            out=root/case; out.mkdir(); io=Recovery()
            if case=='changed_page': io.blocks[F+33]=b'Y'*B
            if case=='changed_bitmap': io.blocks[F+1]=b'\2'+bytes(B-1)
            if case=='changed_header': io.blocks[F]=header(3)
            io.bad_staging=case=='staging'; io.change_protection=case=='bcb'; io.partial_write=case=='partial'
            run=lambda: API['reset_data'](io,old,new,header(2)[24:56].hex(),expected,out,lambda:{'protected':True},save)
            try: run()
            except ValueError:
                assert case!='success'
            else: assert case=='success'
            assert len(io.writes)==(1 if case in ('partial','success') else 0)
            assert (out/'data-reset.claim.json').exists()==(case in ('partial','success'))
            assert (out/'data-reset.result.json').exists()==(case=='success')
            assert io.blocks[F-1]==b'L'*B and io.blocks[F+API['WINDOW_BLOCKS']]==b'R'*B
            if case in ('partial','success'):
                try: run()
                except ValueError as e: assert 'consumed' in str(e)
                else: raise AssertionError('Reset claim reused')
                assert len(io.writes)==1
            if case=='success':
                assert io.read(DEVICE,F,33)==header(2)+bytes(32*B)
                assert io.blocks[F+33]==b'X'*B  # unreachable old payload, not a secure erase
    print('PASS exact preimage, header, staging, BCB, write range, readback failure and one-shot reset')


if __name__=='__main__': main()
