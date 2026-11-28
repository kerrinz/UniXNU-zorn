#!/usr/bin/env python3
"""Export the audited 4 GiB APFS physical store from a local conversion of retained K80 Data."""
import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import stat
import tempfile

PAGE = 4096  # Storage overlay granule.
CHUNK = 1 << 20
DISK_BYTES = 1 << 32


def file_hash(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def regular(path):
    if not path.is_absolute() or path.resolve(strict=True) != path or not stat.S_ISREG(path.stat().st_mode):
        raise ValueError(f'Expected a regular local image: {path}')
    return path


def export(proof_path, audit_path, output):
    proof = json.loads(proof_path.read_text())
    audit = json.loads(audit_path.read_text())
    source = regular(proof_path.resolve().parent / 'journal-replay.hfsx')
    converted = regular(Path(audit['host_image']))
    offset = audit['physical_store_offset']
    if (not proof['read_only_mount'] or not proof['journal_replay_on_local_clone'] or
            audit['source_physical_sha256'] != proof['image_sha256'] or
            audit['journal_replay_sha256'] != proof['inspected_image_sha256'] or not audit['inbox']['complete'] or
            audit['physical_store_bytes'] != DISK_BYTES or source.stat().st_size != DISK_BYTES or
            type(offset) is not int or offset < 0 or offset % PAGE or offset + DISK_BYTES > converted.stat().st_size):
        raise ValueError('The Recovery proof and converted physical store do not describe the same 4 GiB Data volume')
    with converted.open('rb') as data:
        data.seek(offset + 32)
        if data.read(4) != b'NXSB':
            raise ValueError('APFS container header missing at the verified partition offset')
    if os.path.lexists(output):
        raise FileExistsError(output)
    raw = output / 'data26-apfs.raw'
    original_hash = hashlib.sha256()
    result_hash = hashlib.sha256()
    changed = 0
    with tempfile.TemporaryDirectory(dir=output.parent) as scratch:
        staging = Path(scratch) / 'export'
        staging.mkdir()
        clone = staging / raw.name
        system = ctypes.CDLL(None, use_errno=True)
        clonefile = system.clonefile
        clonefile.argtypes = (ctypes.c_char_p, ctypes.c_char_p, ctypes.c_int)
        clonefile.restype = ctypes.c_int
        if clonefile(os.fsencode(source), os.fsencode(clone), 0):
            error = ctypes.get_errno()
            raise OSError(error, os.strerror(error), str(clone))
        clone.chmod(0o600)
        with clone.open('r+b', buffering=0) as dest, converted.open('rb') as disk:
            disk.seek(offset)
            for position in range(0, DISK_BYTES, CHUNK):
                old = os.pread(dest.fileno(), CHUNK, position)
                new = disk.read(CHUNK)
                if len(old) != CHUNK or len(new) != CHUNK:
                    raise ValueError('Image changed during export')
                original_hash.update(old)
                result_hash.update(new)
                if old == new:
                    continue
                for start in range(0, CHUNK, PAGE):
                    page = new[start:start + PAGE]
                    if page != old[start:start + PAGE]:
                        if os.pwrite(dest.fileno(), page, position + start) != PAGE:
                            raise OSError('Short write to the new local image')
                        changed += 1
            os.fsync(dest.fileno())
        if (original_hash.hexdigest() != proof['inspected_image_sha256'] or
                result_hash.hexdigest() != audit['physical_store_sha256'] or file_hash(clone) != result_hash.hexdigest()):
            raise ValueError('Source or exported APFS image differs from the audited bytes')
        clone.chmod(0o400)
        result = dict(candidate=dict(path=str(raw.resolve()), bytes=DISK_BYTES, sha256=result_hash.hexdigest()),
                      snapshot=dict(path=str(proof_path.resolve()), sha256=file_hash(proof_path)),
                      previous_hfsx_sha256=original_hash.hexdigest(), source_physical_sha256=proof['image_sha256'],
                      changed_4k_pages=changed, volume_uuid=audit['volume']['uuid'], audit_sha256=file_hash(audit_path))
        with (staging / 'export.json').open('x') as receipt:
            json.dump(result, receipt, indent=2)
            receipt.write('\n')
        # Darwin RENAME_EXCL publishes the completed image and receipt together.
        rename = system.renamex_np
        rename.argtypes = (ctypes.c_char_p, ctypes.c_char_p, ctypes.c_uint)
        rename.restype = ctypes.c_int
        if rename(os.fsencode(staging), os.fsencode(output), 4):
            error = ctypes.get_errno()
            raise OSError(error, os.strerror(error), str(output))
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--template-proof', required=True, type=Path)
    parser.add_argument('--apfs-readback', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    print(json.dumps(export(args.template_proof, args.apfs_readback, args.output)))
