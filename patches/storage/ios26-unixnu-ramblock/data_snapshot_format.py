"""Data snapshot identities for K80's 23G90 retained-volume formats."""
from pathlib import Path
import re
import struct
from uuid import UUID


def apfs_identity(binding):
    if binding is None:
        return None
    volume = binding['volume_uuid']
    seed = binding['seed_identity']
    if str(UUID(volume)).upper() != volume or not re.fullmatch('[0-9a-f]{64}', seed):
        raise ValueError('Invalid retained APFS volume UUID or seed identity')
    return dict(volume_uuid=volume, seed_identity=seed)


def snapshot_name(binding):
    return 'data26-snapshot.apfs' if binding else 'data26-snapshot.hfsx'


def snapshot_state(binding):
    return 'raw-APFS-reconstructed' if binding else 'raw-HFSX-reconstructed'


def check_superblock(image, binding, length):
    with image.open('rb') as stream:
        block = stream.read(4096)
    if len(block) != 4096:
        raise ValueError('Short Data volume header')
    if binding:
        block_size, blocks = struct.unpack_from('<IQ', block, 36)
        if block[32:36] != b'NXSB' or block_size != 4096 or blocks * block_size != length:
            raise ValueError('Data image does not contain the selected APFS container geometry')
    elif block[1024:1028] != b'HX\x00\x05':
        raise ValueError('Data image does not contain the selected HFSX volume header')


def checked_image(receipt, record, length):
    binding = apfs_identity(record.get('retained_apfs'))
    image = receipt.with_name(snapshot_name(binding))
    if (record['proof_state'] != snapshot_state(binding) or Path(record['image']) != image
            or record['image_bytes'] != length or record['read_only_on_device'] is not True
            or image.resolve(strict=True) != image or not image.is_file()
            or image.stat().st_size != length or image.stat().st_mode & 0o222):
        raise ValueError('Expected the immutable Data snapshot from this recovered trial')
    check_superblock(image, binding, length)
    return image
