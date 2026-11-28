"""Bind the first APFS boot to a recovered HFSX session and its converted volume."""
import hashlib
import json
import os
from pathlib import Path
import runpy
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
STORE = runpy.run_path(str(HERE / 'prepare-retained-store.py'))
FORMAT = runpy.run_path(str(HERE.parent / 'ios26-unixnu-ramblock/data_snapshot_format.py'))


class LocalStore:
    """Read the Recovery block window from its metadata and regular page-area file."""

    def __init__(self, recovery, metadata, pages):
        self.api = recovery
        self.metadata = metadata
        self.pages = pages
        block = recovery['BLOCK']
        if (len(metadata) != (1 + recovery['BITMAP_BLOCKS']) * block
                or os.fstat(pages.fileno()).st_size != recovery['PAGES'] * block):
            raise ValueError('Unexpected split Data store size')

    def read(self, device, lba, count):
        api = self.api
        index = lba - api['FIRST']
        if device != api['DEVICE'] or not 1 <= count <= 65 or index < 0 or index + count > api['WINDOW_BLOCKS']:
            raise ValueError('Read outside the split Data store')
        offset, size = index * api['BLOCK'], count * api['BLOCK']
        prefix = self.metadata[offset:offset + size]
        if len(prefix) == size:
            return prefix
        return prefix + os.pread(self.pages.fileno(), size - len(prefix), offset + len(prefix) - len(self.metadata))


def converted_baseline(store_path, snapshot_path, proof_path, binding, header, seed, recovery):
    digest = STORE['digest']
    record = json.loads(store_path.read_text())
    snapshot = json.loads(snapshot_path.read_text())
    proof = json.loads(proof_path.read_text())
    length = recovery['PAGES'] * recovery['BLOCK']
    if not binding or FORMAT['apfs_identity'](record) != binding or snapshot.get('retained_apfs') is not None:
        raise ValueError('First conversion requires an HFSX source and the selected APFS volume')
    original = FORMAT['checked_image'](snapshot_path, snapshot, length)
    area = STORE['image'](Path(record['page_area']))
    export_path = area.with_name('export.json')
    exported = json.loads(export_path.read_text())
    if (proof_path != snapshot_path.with_name('template-proof.json') or proof['run'] != snapshot['run']
            or not proof['read_only_mount'] or proof['image_sha256'] != snapshot['image_sha256']
            or digest(original) != snapshot['image_sha256']
            or exported['source_physical_sha256'] != snapshot['image_sha256']
            or exported['previous_hfsx_sha256'] != proof['inspected_image_sha256']
            or exported['snapshot'] != dict(path=str(proof_path), sha256=digest(proof_path))
            or exported['volume_uuid'] != binding['volume_uuid'] or record['seed_sha256'] != digest(seed)
            or area.resolve() != area or area.stat().st_mode & 0o222
            or exported['candidate'] != dict(path=str(area), bytes=length, sha256=digest(area))):
        raise ValueError('APFS export does not preserve the selected Recovery image')
    prefix = store_path.with_name('header-and-bitmap.bin')
    metadata = prefix.read_bytes()
    recovery['verify_header'](header, binding['seed_identity'])
    if (metadata[:len(header)] != header or hashlib.sha256(metadata).hexdigest() != record['metadata_sha256']
            or record['page_area_sha256'] != exported['candidate']['sha256']):
        raise ValueError('Converted Data metadata or logical image differs')
    FORMAT['check_superblock'](area, binding, length)
    with tempfile.TemporaryDirectory() as tmp:
        check = Path(tmp) / 'check-retained-store'
        STORE['build_reader'](HERE.parents[3] / 'UniXNU/drivers/RamBlock', check)
        opened = subprocess.check_output([check, seed, prefix, area], text=True).split()
    if opened != [record['page_area_sha256'], str(record['retained_pages'])]:
        raise ValueError('Cold reopen of the converted Data store failed')
    with area.open('rb') as pages:
        overlay = recovery['save_overlay'](LocalStore(recovery, metadata, pages), header, None, record['retained_pages'])
    if overlay['page_count'] != record['retained_pages']:
        raise ValueError('Converted page count differs from the RamBlock reader')
    return dict(source_run=snapshot['run'], source_image_sha256=snapshot['image_sha256'],
                source_snapshot_sha256=digest(snapshot_path), retained_apfs=binding, image=exported['candidate'],
                export_sha256=digest(export_path), store_sha256=digest(store_path),
                header_sha256=hashlib.sha256(header).hexdigest(), overlay=overlay, device_access=False)


def baseline_image(expected, binding, measured):
    """Use the local converted image only after the preboot Recovery read matches."""
    if (not binding or expected['retained_apfs'] != binding or expected['device_access'] is not False
            or set(measured) != {'page_count', 'bitmap_sha256', 'captured_extents_sha256'}
            or measured != expected['overlay']):
        raise ValueError('Installed Data did not match the converted APFS baseline')
    record = expected['image']
    area = STORE['image'](Path(record['path']))
    if (area.resolve() != area or area.stat().st_mode & 0o222 or area.stat().st_size != record['bytes']
            or STORE['digest'](area) != record['sha256']):
        raise ValueError('Converted baseline image changed')
    FORMAT['check_superblock'](area, binding, record['bytes'])
    return area
