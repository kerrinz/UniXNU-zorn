#!/usr/bin/env python3
"""Check an archived K80 Data store against the iOS 26 root and storage pins."""
import argparse
import hashlib
import importlib.util
import os
import stat
import json
import struct
import zlib
from pathlib import Path


def inspect(descriptor, review, before, after):
    partition = descriptor["partition"]
    data = descriptor["Data"]
    layout = review["root_layout"]
    if layout["partition"] != partition or partition["name"] != "unixnu":
        raise ValueError("Boot review and dedicated partition differ")
    block = partition["lba_bytes"]
    pages = data["pages"]
    bitmap_blocks = (pages + block * 8 - 1) // (block * 8)
    begin = data["relative_first_lba"] * block
    end = begin + data["window_blocks"] * block
    root = layout["root26"]
    log = descriptor["log"]
    log_end = (log["relative_lba"] + log["blocks"]) * block
    if (block != 4096 or data["bitmap_blocks"] != bitmap_blocks
            or data["window_blocks"] != pages + bitmap_blocks + 1
            or not max(descriptor["system"]["image_bytes"], log_end) <= begin < end <= root["relative_lba"] * block
            or root["relative_lba"] * block + root["bytes"] != root["relative_end"]
            or root["relative_end"] > partition["bytes"]
            or layout["Data"] != dict(relative_start=begin, relative_end=end, read_only=True)):
        raise ValueError("Data allocation overlaps a protected boundary or differs from the reviewed extent")

    if len(before) != block * (1 + bitmap_blocks) or before != after:
        raise ValueError("Retained Data header and bitmap differ across the trial")
    version, bits_per_page, stored_pages = struct.unpack_from("<IIQ", before, 8)
    generation, checksum = struct.unpack_from("<II", before, 56)
    if (before[:8] != b"SHNGDATA" or (version, bits_per_page, stored_pages) != (1, 64, pages)
            or not generation or zlib.crc32(before[:60]) != checksum
            or before[24:56].hex() != data["seed_sha256"]):
        raise ValueError("Retained Data header or original seed identity is invalid")
    bitmap = int.from_bytes(before[block:], "little")
    if bitmap >> pages:
        raise ValueError("Retained Data bitmap includes pages outside its logical extent")

    return dict(boot_tag=review["boot_tag"], metadata_sha256=hashlib.sha256(before).hexdigest(),
                seed_sha256=data["seed_sha256"], configured_volume_uuid=data["volume_uuid"],
                overlay_pages=bitmap.bit_count(), relative_first_lba=begin // block,
                window_blocks=data["window_blocks"], root26_first_lba=root["relative_lba"])


def reconstruct(descriptor, metadata, seed, window, output, decoder):
    """Materialize the verified overlay as a sparse host file for read-only APFS checks."""
    data = descriptor["Data"]
    block = descriptor["partition"]["lba_bytes"]
    with seed.open("rb") as packed:
        blob = packed.read(decoder.MAX_INPUT + 1)
    logical, extents = decoder.regions(blob)
    if logical != data["pages"] * block or decoder.logical_hash(logical, extents) != data["seed_sha256"]:
        raise ValueError("Packed seed differs from the retained overlay identity")
    header_blocks = 1 + data["bitmap_blocks"]
    digest = hashlib.sha256()
    copied = 0
    with window.open("rb") as source:
        info = os.fstat(source.fileno())
        if not stat.S_ISREG(info.st_mode) or info.st_size != data["window_blocks"] * block:
            raise ValueError("Expected an exact archived Data window in a regular file")
        if source.read(header_blocks * block) != metadata:
            raise ValueError("Archived window metadata differs from the reviewed snapshot")
        with output.open("xb") as target:
            try:
                target.truncate(logical)
                for offset, payload in extents:
                    target.seek(offset)
                    target.write(payload)
                for byte_index, bits in enumerate(metadata[block:]):
                    while bits:
                        bit = (bits & -bits).bit_length() - 1
                        bits &= bits - 1
                        index = byte_index * 8 + bit
                        source.seek((header_blocks + index) * block)
                        page = source.read(block)
                        if len(page) != block:
                            raise ValueError("Short read from the archived window")
                        digest.update(struct.pack("<Q", index))
                        digest.update(page)
                        # Zero-valued overlay pages can replace nonzero seed pages.
                        target.seek(index * block)
                        target.write(page)
                        copied += 1
                current = os.fstat(source.fileno())
                if (info.st_size, info.st_mtime_ns, info.st_ctime_ns) != (
                        current.st_size, current.st_mtime_ns, current.st_ctime_ns):
                    raise ValueError("Archived window changed during reconstruction")
                target.flush()
                os.fsync(target.fileno())
            except BaseException:
                output.unlink()
                raise
    return dict(logical_bytes=logical, applied_pages=copied, indexed_overlay_sha256=digest.hexdigest(),
                packed_seed_sha256=hashlib.sha256(blob).hexdigest())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("trial", type=Path, help="Archived trial directory containing before/after Data metadata")
    parser.add_argument("--reconstruct", nargs=4, type=Path,
                        metavar=("PACKED_SEED", "ARCHIVED_WINDOW", "OUTPUT", "PACKED_DECODER"))
    args = parser.parse_args()
    repository = Path(__file__).resolve().parents[1]
    descriptor = json.loads((repository / "storage/unixnu64.json").read_bytes())
    review = json.loads((args.trial.parent / "boot-review.json").read_bytes())
    before = (args.trial / "before-Data_metadata.bin").read_bytes()
    after = (args.trial / "after-Data_metadata.bin").read_bytes()
    result = inspect(descriptor, review, before, after)
    if args.reconstruct:
        seed, archive, output, decoder_path = args.reconstruct
        spec = importlib.util.spec_from_file_location("packed_ramdisk", decoder_path)
        decoder = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(decoder)
        result["reconstruction"] = reconstruct(descriptor, before, seed, archive, output, decoder)
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
