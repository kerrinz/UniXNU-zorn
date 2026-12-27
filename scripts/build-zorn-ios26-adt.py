#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Generate the Redmi K80 (zorn, SM8650) iOS 26.6.2 (23G90) Apple DeviceTree (ADT).

Reads the open-source hardware specification from
profiles/os/ios-26.6.2-23G90/k80-hw-adt-spec.json and synthesizes dynamic,
NVRAM, MAC, root-volume, TrustCache, and optional boot-manifest-hash properties
at build time.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import struct
import zlib


REPO = Path(__file__).resolve().parents[1]
DEFAULT_SPEC = REPO / 'profiles/os/ios-26.6.2-23G90/k80-hw-adt-spec.json'
ROOT_WINDOW_HDR = REPO / 'native/ios26/board/include/ZornRootWindow26.h'


def empty_nvram_proxy() -> list[tuple[str, bytes]]:
    """Build a fresh volatile 8 KiB CHRP NVRAM bank for upstream IODTNVRAM."""
    def header(name: bytes, size: int) -> bytearray:
        raw = bytearray(struct.pack('<BBH12s', 0x70, 0, size // 16, name))
        checksum = sum(raw)
        while checksum > 255:
            checksum = (checksum & 255) + (checksum >> 8)
        raw[1] = checksum
        return raw

    image = bytearray(8192)
    image[:16] = header(b'nvram', 32)
    image[32:48] = header(b'common', 16 + 2048)
    free_at = 32 + 16 + 2048
    image[free_at:free_at + 16] = header(b'free', len(image) - free_at)
    struct.pack_into('<I', image, 16, zlib.adler32(image[20:]))
    return [
        ('nvram-bank-size', struct.pack('<I', len(image))),
        ('nvram-bank-count', struct.pack('<I', 1)),
        ('nvram-current-bank', struct.pack('<I', 0)),
        ('nvram-proxy-data', bytes(image)),
    ]


def decode_value(val: dict) -> bytes:
    if 'str' in val:
        return val['str'].encode('ascii') + b'\0'
    if 'strlist' in val:
        return b''.join(s.encode('ascii') + b'\0' for s in val['strlist'])
    if 'u32' in val:
        items = val['u32']
        return struct.pack(f'<{len(items)}I', *items)
    if 'hex' in val:
        return bytes.fromhex(val['hex'])
    raise ValueError(f'Unsupported ADT value encoding: {val!r}')


def parse_c_byte_array(text: str, symbol: str) -> bytes:
    m = re.search(rf'\b{re.escape(symbol)}\s*\[\s*\]\s*=\s*\{{([^}}]+)\}}', text)
    if not m:
        raise ValueError(f'Could not find {symbol}[] in {ROOT_WINDOW_HDR}')
    vals = [int(tok.strip(), 0) for tok in m.group(1).split(',') if tok.strip()]
    return bytes(vals)


def derive_local_mac(seed: str, role: str) -> bytes:
    raw = bytearray(hashlib.sha256(f'UniXNU:zorn:{role}:v1\0{seed}'.encode('utf-8')).digest()[:6])
    raw[0] = (raw[0] & 0xfc) | 0x02  # locally administered unicast
    return bytes(raw)


def parse_mac(text: str) -> bytes:
    parts = text.replace(':', '').replace('-', '')
    raw = bytes.fromhex(parts)
    if len(raw) != 6:
        raise ValueError(f'Invalid 6-byte MAC address: {text!r}')
    return raw


def encode_node(props: list[tuple[str, bytes]], children: list[bytes]) -> bytes:
    out = bytearray(struct.pack('<II', len(props), len(children)))
    for name, data in props:
        name_b = name.encode('ascii')
        if len(name_b) >= 32:
            raise ValueError(f'ADT property name too long: {name!r}')
        out.extend(struct.pack('<32sI', name_b, len(data)))
        out.extend(data)
        out.extend(bytes((-len(data)) & 3))
    for ch in children:
        out.extend(ch)
    return bytes(out)


def parse_adt(data: bytes, at: int = 0, depth: int = 0) -> tuple[tuple[list[tuple[str, bytes]], list], int]:
    if depth > 32 or at + 8 > len(data):
        raise ValueError('Invalid ADT node header')
    nprops, nchildren = struct.unpack_from('<II', data, at)
    if nprops > 256 or nchildren > 256:
        raise ValueError('Invalid ADT counts')
    at += 8
    props: list[tuple[str, bytes]] = []
    for _ in range(nprops):
        if at + 36 > len(data):
            raise ValueError('Truncated ADT property')
        name = data[at:at + 32].split(b'\0', 1)[0].decode('ascii')
        size = struct.unpack_from('<I', data, at + 32)[0] & 0x7fffffff
        at += 36
        if at + size > len(data):
            raise ValueError('ADT property exceeds input')
        props.append((name, data[at:at + size]))
        at += (size + 3) & ~3
    children = []
    for _ in range(nchildren):
        child, at = parse_adt(data, at, depth + 1)
        children.append(child)
    return (props, children), at


def find_node(tree, path: str):
    cur = tree
    for part in path.strip('/').split('/'):
        if not part:
            continue
        matches = [c for c in cur[1] if dict(c[0]).get('name', b'').rstrip(b'\0').decode('ascii') == part]
        if len(matches) != 1:
            return None
        cur = matches[0]
    return cur


def count_nodes(tree) -> int:
    return 1 + sum(count_nodes(c) for c in tree[1])


def verify_adt(data: bytes) -> dict:
    tree, end = parse_adt(data)
    if end != len(data):
        raise ValueError(f'ADT trailing bytes: parsed {end} of {len(data)}')

    # Verify exact round-trip re-encoding
    def reencode(node) -> bytes:
        return encode_node(node[0], [reencode(c) for c in node[1]])

    if reencode(tree) != data:
        raise ValueError('ADT round-trip re-encoding mismatch')

    required_paths = (
        '/chosen',
        '/chosen/memory-map',
        '/cpus',
        '/psci',
        '/arm-io/gic',
        '/arm-io/gpu',
        '/arm-io/gmu',
        '/arm-io/ufshc',
        '/arm-io/apps-smmu',
        '/arm-io/gpu-smmu/gpu-qtb',
        '/arm-io/gpucc',
        '/arm-io/kgsl-iommu',
        '/arm-io/ft3683',
        '/arm-io/wlan',
        '/product/audio',
        '/buttons',
        '/baseband',
        '/soc/rsc',
        '/gcc',
        '/command-db',
        '/gpu-bus-source',
    )
    for path in required_paths:
        if find_node(tree, path) is None:
            raise ValueError(f'ADT missing required node: {path}')

    cpus = find_node(tree, '/cpus')
    if len(cpus[1]) != 8:
        raise ValueError(f'Expected 8 CPU nodes, got {len(cpus[1])}')
    mm = dict(find_node(tree, '/chosen/memory-map')[0])
    if mm.get('TrustCache') != bytes(16):
        raise ValueError('ADT /chosen/memory-map/TrustCache must be 16 zero bytes')
    audio = dict(find_node(tree, '/product/audio')[0])
    if audio.get('acoustic-id') != struct.pack('<I', 0x1f55):
        raise ValueError('ADT /product/audio/acoustic-id must be 0x1f55')
    return {'nodes': count_nodes(tree), 'bytes': len(data)}


def build_adt(
    spec_path: Path,
    *,
    memory_gib: int = 8,
    root_image_sha256: bytes | None = None,
    root_window: bytes | None = None,
    boot_manifest_hash: bytes | None = None,
    mac_wifi: bytes | None = None,
    mac_bt: bytes | None = None,
    mac_eth: bytes | None = None,
    mac_seed: str = 'zorn-ios26-from-scratch',
    random_seed: bytes | None = None,
) -> bytes:
    if not (1 <= memory_gib <= 16):
        raise ValueError(f'Invalid --memory-gib: {memory_gib}')
    if root_image_sha256 is None or root_window is None:
        hdr_text = ROOT_WINDOW_HDR.read_text()
        if root_image_sha256 is None:
            root_image_sha256 = parse_c_byte_array(hdr_text, 'ImageSha256')
        if root_window is None:
            root_window = parse_c_byte_array(hdr_text, 'WindowBytes')
    if len(root_image_sha256) != 32:
        raise ValueError(f'root-image-sha256 must be 32 bytes, got {len(root_image_sha256)}')
    if len(root_window) != 20:
        raise ValueError(f'root-window must be 20 bytes, got {len(root_window)}')
    if boot_manifest_hash is not None and len(boot_manifest_hash) != 48:
        raise ValueError(f'boot-manifest-hash must be 48 bytes (96 hex chars), got {len(boot_manifest_hash)}')

    wifi = mac_wifi if mac_wifi is not None else derive_local_mac(mac_seed, 'wifi0')
    bt = mac_bt if mac_bt is not None else derive_local_mac(mac_seed, 'bluetooth0')
    eth = mac_eth if mac_eth is not None else derive_local_mac(mac_seed, 'ethernet0')
    rseed = random_seed if random_seed is not None else os.urandom(256)
    if len(rseed) != 256:
        raise ValueError(f'random-seed must be 256 bytes, got {len(rseed)}')

    nvram = empty_nvram_proxy()
    mem_bytes = struct.pack('<Q', memory_gib * 1024 * 1024 * 1024)

    spec = json.loads(spec_path.read_text())

    def render(node_spec: dict, path: str = '') -> bytes:
        raw_props = [(k, decode_value(v)) for k, v in node_spec['props']]
        nm = dict(raw_props).get('name', b'').rstrip(b'\0').decode('ascii')
        cur = f'{path}/{nm}'

        if cur == '/device-tree/chosen':
            # Preserve exact ordering expected by DarwinBoot26.efi and XNU.
            props: list[tuple[str, bytes]] = []
            for k, v in raw_props:
                props.append((k, v))
                if k == 'name':
                    props.append(('random-seed', rseed))
                elif k == 'dram-size':
                    props.extend(nvram)
                    props.append(('darwinboot-memory-size', mem_bytes))
                elif k == 'zorn,ddr-device-type':
                    props.append(('zorn26,root-image-sha256', root_image_sha256))
                    props.append(('zorn26,root-window', root_window))
                elif k == 'display-scale':
                    props.append(('mac-address-wifi0', wifi))
                    props.append(('mac-address-bluetooth0', bt))
                    props.append(('mac-address-ethernet0', eth))
            if boot_manifest_hash is not None:
                props.append(('boot-manifest-hash', boot_manifest_hash))
            raw_props = props
        elif cur == '/device-tree/chosen/memory-map':
            raw_props.append(('TrustCache', bytes(16)))
        elif cur == '/device-tree/arm-io/wlan':
            raw_props.append(('local-mac-address', wifi))

        children = [render(c, cur) for c in node_spec['children']]
        return encode_node(raw_props, children)

    data = render(spec['tree'])
    verify_adt(data)
    return data


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', '-o', type=Path, required=True, help='output ADT path')
    parser.add_argument('--spec', type=Path, default=DEFAULT_SPEC, help='hardware ADT JSON spec')
    parser.add_argument('--memory-gib', type=int, default=8, help='DarwinBoot contiguous window in GiB')
    parser.add_argument('--root-image-sha256', type=str, default=None, help='64-hex SHA-256 of the OS root image')
    parser.add_argument('--root-window-hex', type=str, default=None, help='40-hex zorn26,root-window descriptor')
    parser.add_argument('--boot-manifest-hash', type=str, default=None, help='optional 96-hex SHA-384 Preboot hash')
    parser.add_argument('--mac-wifi', type=str, default=None, help='explicit Wi-Fi MAC (6 bytes)')
    parser.add_argument('--mac-bt', type=str, default=None, help='explicit Bluetooth MAC (6 bytes)')
    parser.add_argument('--mac-eth', type=str, default=None, help='explicit Ethernet MAC (6 bytes)')
    parser.add_argument('--mac-seed', type=str, default='zorn-ios26-from-scratch',
                        help='seed for deterministic locally-administered MACs')
    args = parser.parse_args()

    data = build_adt(
        args.spec.resolve(),
        memory_gib=args.memory_gib,
        root_image_sha256=bytes.fromhex(args.root_image_sha256) if args.root_image_sha256 else None,
        root_window=bytes.fromhex(args.root_window_hex) if args.root_window_hex else None,
        boot_manifest_hash=bytes.fromhex(args.boot_manifest_hash) if args.boot_manifest_hash else None,
        mac_wifi=parse_mac(args.mac_wifi) if args.mac_wifi else None,
        mac_bt=parse_mac(args.mac_bt) if args.mac_bt else None,
        mac_eth=parse_mac(args.mac_eth) if args.mac_eth else None,
        mac_seed=args.mac_seed,
    )
    info = verify_adt(data)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(data)
    digest = hashlib.sha256(data).hexdigest()
    print(f'[adt] PASS: {args.output} ({info["bytes"]} B, {info["nodes"]} nodes, sha256={digest[:16]}...)')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
