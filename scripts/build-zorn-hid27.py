#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build K80 IOHIDDevice (ZornHidInput27) for iOS/iPadOS 27 (24A446).

Self-contained builder with zero dependencies on other device repositories.
Compiles ZornHidInput27.cpp against pinned public IOHIDFamily headers,
audits all 207 arm64e PAC vtable slots against the active OS profile's
reviewed hid-device fixture, and emits BTI/B trampolines relocated by XnuPrelink.
"""
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys

ROOT = Path.cwd()
DEVICE = Path(os.environ.get('UNIXNU_DEVICE') or json.loads((ROOT.parents[1] / 'state.json').read_text())['device']).resolve()
OUT = ROOT / 'build/zorn-hid27'
OUT.mkdir(parents=True, exist_ok=True)

sys.path.insert(0, str(ROOT / 'scripts'))
from kernel_target import ARCH, IOS_VERSION, TRIPLE

BUILD = os.environ.get('UNIXNU_IPSW_BUILD') or '24A446'
if ARCH != 'arm64e' or not IOS_VERSION.startswith('27.') or BUILD != '24A446':
    raise SystemExit(f'build-zorn-hid27.py supports arm64e iPadOS/iOS 27 (24A446), got {ARCH} {IOS_VERSION} {BUILD}')

state_data = json.loads((ROOT.parents[1] / 'state.json').read_text()) if (ROOT.parents[1] / 'state.json').is_file() else {}
OS_PROFILE = os.environ.get('UNIXNU_OS_PROFILE') or state_data.get('os_profile') or ''
if not OS_PROFILE or '/' in OS_PROFILE or OS_PROFILE.endswith('.toml'):
    OS_PROFILE = Path(OS_PROFILE).parent.name if OS_PROFILE.endswith('.toml') else ''
if not OS_PROFILE and len(ROOT.parents) >= 3 and ROOT.parents[2].name in ('ios-27.0.1-24A446-v57ap', 'ipados-27.0.1-24A446'):
    OS_PROFILE = ROOT.parents[2].name

if OS_PROFILE == 'ios-27.0.1-24A446-v57ap':
    POLICY_DIR = DEVICE / 'scripts/policies/ios-27.0.1-24A446-v57ap'
    HID_ABI_PATH = POLICY_DIR / f'hid-device-{BUILD}-v57ap.json'
    DISPLAY_ABI_PATH = POLICY_DIR / f'legacy-display-{BUILD}-v57ap.json'
else:
    POLICY_DIR = DEVICE / 'scripts/policies/ipados-27.0.1-24A446'
    HID_ABI_PATH = POLICY_DIR / f'hid-device-{BUILD}.json'
    DISPLAY_ABI_PATH = POLICY_DIR / f'legacy-display-{BUILD}.json'

hid_abi = json.loads(HID_ABI_PATH.read_text())
display_abi = json.loads(DISPLAY_ABI_PATH.read_text())
require = lambda v, why: None if v else (_ for _ in ()).throw(SystemExit(why))  # noqa: E731


def run(cmd, **kw):
    return subprocess.check_output([str(x) for x in cmd], timeout=300, **kw)


def discriminator(name):
    mask = (1 << 64) - 1
    rotl = lambda x, b: ((x << b) | (x >> (64 - b))) & mask  # noqa: E731
    key = bytes([0xb5, 0xd4, 0xc9, 0xeb, 0x79, 0x10, 0x4a, 0x79, 0x6f, 0xec, 0x8b, 0x1b, 0x42, 0x87, 0x81, 0xd4])
    k0, k1 = struct.unpack('<2Q', key)
    v = [0x736f6d6570736575 ^ k0, 0x646f72616e646f6d ^ k1, 0x6c7967656e657261 ^ k0, 0x7465646279746573 ^ k1]

    def rounds(n):
        for _ in range(n):
            v[0] = (v[0] + v[1]) & mask; v[1] = rotl(v[1], 13) ^ v[0]; v[0] = rotl(v[0], 32)
            v[2] = (v[2] + v[3]) & mask; v[3] = rotl(v[3], 16) ^ v[2]
            v[0] = (v[0] + v[3]) & mask; v[3] = rotl(v[3], 21) ^ v[0]
            v[2] = (v[2] + v[1]) & mask; v[1] = rotl(v[1], 17) ^ v[2]; v[2] = rotl(v[2], 32)

    data = name.encode()
    full = len(data) & ~7
    for i in range(0, full, 8):
        m = struct.unpack_from('<Q', data, i)[0]
        v[3] ^= m; rounds(2); v[0] ^= m
    b = len(data) << 56 & mask
    for i, c in enumerate(data[full:]):
        b |= c << (8 * i)
    v[3] ^= b; rounds(2); v[0] ^= b; v[2] ^= 0xff; rounds(4)
    return (v[0] ^ v[1] ^ v[2] ^ v[3]) % 0xffff + 1


def macho(data):
    magic, cpu, _, _, count = struct.unpack_from('<5I', data)
    require(magic == 0xfeedfacf and cpu == 0x100000c, 'Expected arm64e Mach-O object')
    commands, segments, offset = [], [], 32
    for _ in range(count):
        command, size = struct.unpack_from('<2I', data, offset)
        commands.append((command, offset, size))
        if command == 0x19:
            nsects = struct.unpack_from('<I', data, offset + 64)[0]
            sections = []
            for i in range(nsects):
                at = offset + 72 + 80 * i
                va, length, fileoff = struct.unpack_from('<QQI', data, at + 32)
                sections.append({
                    'name': data[at:at + 16].rstrip(b'\0').decode(),
                    'va': va,
                    'size': length,
                    'fileoff': fileoff,
                    'command_offset': at,
                })
            segments.append({'sections': sections})
        offset += size
    return {'commands': commands, 'segments': segments}


def object_symbols(data):
    commands = macho(data)['commands']
    st = next(p for c, p, _ in commands if c == 2)
    sy, count, strings, _ = struct.unpack_from('<4I', data, st + 8)
    found = []
    for i in range(count):
        ix, kind, _, _, va = struct.unpack_from('<IBBHQ', data, sy + i * 16)
        found.append((data[strings + ix:data.index(b'\0', strings + ix)].decode(), va, kind))
    return found


def object_vtable(data, found, name, count):
    va = next(v for n, v, _ in found if n == name)
    entries = {}
    for segment in macho(data)['segments']:
        for sec in segment['sections']:
            if sec['va'] <= va < sec['va'] + sec['size']:
                ro, rc = struct.unpack_from('<2I', data, sec['command_offset'] + 56)
                for i in range(rc):
                    offset, bits = struct.unpack_from('<2I', data, ro + i * 8)
                    if bits >> 27 & 1 and bits >> 25 & 3 == 3 and bits >> 28 == 11:
                        entries[sec['va'] + offset] = (
                            found[bits & 0xffffff][0],
                            struct.unpack_from('<Q', data, sec['fileoff'] + offset)[0],
                        )
    return [entries.get(va + 16 + i * 8) for i in range(count)]


# Stage pinned public IOHIDFamily headers and TargetConditionals.h.
hid_src = ROOT / 'refer/IOHIDFamily'
require(hid_src.is_dir(), f'Missing pinned IOHIDFamily source at {hid_src}')
mac_sdk = Path(run(['xcrun', '--sdk', 'macosx', '--show-sdk-path'], text=True).strip())
include = OUT / 'include'
if include.exists():
    shutil.rmtree(include)
for src_dir, rel in ((hid_src / 'IOHIDFamily', 'IOKit/hid'),
                     (hid_src / 'IOHIDSystem/IOKit/hidsystem', 'IOKit/hidsystem')):
    dst_dir = include / rel
    dst_dir.mkdir(parents=True, exist_ok=True)
    for hdr in sorted(src_dir.glob('*.h')):
        shutil.copyfile(hdr, dst_dir / hdr.name)
shutil.copyfile(mac_sdk / 'usr/include/TargetConditionals.h', include / 'TargetConditionals.h')
sdk_kernel = mac_sdk / 'System/Library/Frameworks/Kernel.framework/Versions/A/Headers'

recipe = json.loads((ROOT / 'build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json').read_text().strip().rstrip(','))


def compile_cpp(src, dst, extra=()):
    cmd, args, i = [], recipe['arguments'], 0
    replaced = False
    while i < len(args):
        value = args[i]
        if value == recipe['file']:
            cmd.append(str(src))
            replaced = True
        elif value == '-o':
            cmd += ['-o', str(dst)]
            i += 1
        elif value in ('-MF', '-MT', '-MQ', '-MJ'):
            i += 1
        elif value in ('-MD', '-MMD', '-MP'):
            pass
        elif value == '-Xclang' and i + 1 < len(args) and args[i + 1].startswith('-W'):
            i += 1
        elif not value.startswith('-W'):
            cmd.append(value)
        i += 1
    require(replaced, 'Kernel C++ compile record does not contain its source file argument')
    cmd += [
        '-Os', '-Wall', '-Wextra', '-Werror',
        '-Wno-unused-parameter', '-Wno-unnecessary-virtual-specifier',
        '-Wno-c99-designator', '-Wno-reorder-init-list',
        '-Wno-deprecated-enum-enum-conversion', '-mgeneral-regs-only',
        '-I', str(ROOT / '.cache/xnu-work/osfmk'),
        *extra,
    ]
    run(cmd, cwd=recipe['directory'])


hid_input_src = DEVICE / 'native/display/ZornHidInput27.cpp'
hid_probe_src = DEVICE / 'native/display/ZornHidProbe27.cpp'
hid_obj = OUT / 'ZornHidInput27.o'
compile_cpp(hid_input_src, hid_obj, ('-I', str(include), '-idirafter', str(sdk_kernel)))
compile_cpp(DEVICE / 'native/display/ZornSpuClient.cpp', OUT / 'ZornSpuClient.o')
compile_cpp(hid_probe_src, OUT / 'ZornHidProbe27.o')
# Hoist nested struct geni_dma for C++ namespace inclusion of GeniSpi.c.
geni_inc = OUT / 'geni-inc'
geni_inc.mkdir(parents=True, exist_ok=True)
geni_h = (DEVICE / 'native/ios26/board/include/GeniSpi.h').read_text()
old_dma = (
    '    struct geni_dma {\n'
    '        void *ctx;\n'
    '        void (*clean)(void *ctx, void *virt, size_t len);        // write back CPU-dirty lines before the engine reads\n'
    '        void (*clean_inval)(void *ctx, void *virt, size_t len);  // write back and drop before the engine writes\n'
    '        void (*inval)(void *ctx, void *virt, size_t len);        // drop stale lines after the engine wrote\n'
    '        uint8_t *tx_virt, *rx_virt;\n'
    '        uint64_t tx_phys, rx_phys;\n'
    '        size_t size;\n'
    '    } dma;'
)
require(old_dma in geni_h and 'struct geni_spi {' in geni_h, 'Unexpected GeniSpi.h layout for geni_dma hoist')
hoisted_dma = (
    'struct geni_dma {\n'
    '    void *ctx;\n'
    '    void (*clean)(void *ctx, void *virt, size_t len);\n'
    '    void (*clean_inval)(void *ctx, void *virt, size_t len);\n'
    '    void (*inval)(void *ctx, void *virt, size_t len);\n'
    '    uint8_t *tx_virt, *rx_virt;\n'
    '    uint64_t tx_phys, rx_phys;\n'
    '    size_t size;\n'
    '};\n\nstruct geni_spi {'
)
(geni_inc / 'GeniSpi.h').write_text(
    geni_h.replace('struct geni_spi {', hoisted_dma, 1).replace(old_dma, '    struct geni_dma dma;', 1)
)

compile_cpp(DEVICE / 'native/display/ZornInputWorker27.cpp', OUT / 'ZornInputWorker27.o',
            ('-Wno-implicit-int-conversion', '-Wno-sign-conversion',
             '-I', str(geni_inc),
             '-I', str(DEVICE / 'native/input'),
             '-I', str(DEVICE / 'native/ios26/board/include'),
             '-I', str(DEVICE / 'native/ios26/board'),
             '-I', str(DEVICE / 'patches/gpu/ios26-perf-dvfs')))

# Audit vtable slots and bind original IOHIDDevice methods.
slide = int(hid_abi['collection_slide'], 16)
hid_slots = [(int(t, 16), int(d, 16)) for t, d in hid_abi['slots']]
display_slots = [(int(t, 16), int(d, 16)) for t, d in display_abi['slots']]
pure_target = int(display_abi['pure_target'], 16) if 'pure_target' in display_abi else display_slots[214][0]
hid_pure = {i for i, (t, _) in enumerate(hid_slots) if t == pure_target}

hid_raw = hid_obj.read_bytes()
hid_found = object_symbols(hid_raw)
vt_name = '__ZTV14ZornHidInput27'
entries = object_vtable(hid_raw, hid_found, vt_name, len(hid_slots))
require(all(entries), f'{vt_name}: expected all {len(hid_slots)} IOHIDDevice entries')

hid_bindings = {n: int(v, 16) + slide for n, v in hid_abi['bindings'].items()}
slot_of = {}
for i, entry in enumerate(entries):
    if entry and '11IOHIDDevice' in entry[0]:
        require(slot_of.setdefault(entry[0], i) == i, f'{entry[0]}: inconsistent slot index')

by_diversity = {}
for i, (_, d) in enumerate(hid_slots):
    by_diversity.setdefault(d, []).append(i)

for name in sorted({n for n, _, k in hid_found if k == 1 and '11IOHIDDevice' in n} - set(hid_bindings)):
    if name in slot_of:
        slot = slot_of[name]
    else:
        matches = by_diversity.get(discriminator(name[1:]), [])
        require(len(matches) == 1, f'{name}: expected unique IOHIDDevice slot for discriminator')
        slot = matches[0]
    require(slot not in hid_pure, f'{name}: cannot bind abstract original slot {slot}')
    hid_bindings[name] = hid_slots[slot][0] + slide

for i, (name, word) in enumerate(entries):
    require(word >> 63 and word >> 48 & 1 and word >> 49 & 3 == 0 and (word >> 32) & 0xffff == hid_slots[i][1],
            f'{vt_name} slot {i} ({name}) diversity mismatch (expected {hid_slots[i][1]:#x})')
    if '11IOHIDDevice' in name:
        require(hid_bindings.get(name) == hid_slots[i][0] + slide, f'{vt_name} slot {i} ({name}) wrong target')

HID_DATA = {'__ZN11IOHIDDevice10gMetaClassE', '__ZTV11IOHIDDevice'}
hid_text, hid_addresses = '.text\n.p2align 2\n', ''
for name, va in sorted(hid_bindings.items()):
    if name in HID_DATA:
        hid_addresses += f'.globl {name}\n.set {name}, {va:#x}\n'
    else:
        hid_addresses += f'.globl {name}.original\n.set {name}.original, {va:#x}\n'
        hid_text += f'.globl {name}\n{name}:\n bti c\n b {name}.original\n'
(OUT / 'hid-bindings.S').write_text(hid_text)
(OUT / 'hid-addresses.S').write_text(hid_addresses)

ios_sdk = run(['xcrun', '--sdk', 'iphoneos', '--show-sdk-path'], text=True).strip()
# iPadOS builds HID without the audio archive. Keep descriptor tables local.
run(['xcrun', 'clang', '-target', TRIPLE, '-isysroot', ios_sdk, '-std=c11',
     '-Os', '-Wall', '-Wextra', '-Werror', '-ffreestanding', '-mkernel', '-mgeneral-regs-only',
     '-c', DEVICE / 'drivers/ZornSensors/SensorsHid.c', '-o', OUT / 'SensorsHid.o'])
for stem in ('hid-bindings', 'hid-addresses'):
    run(['xcrun', 'clang', '-target', TRIPLE, '-isysroot', ios_sdk, '-c', OUT / f'{stem}.S', '-o', OUT / f'{stem}.o'])

llvm = Path(run(['brew', '--prefix', 'llvm'], text=True).strip()) / 'bin'
hid_late = OUT / 'ZornHidInput27.late.o'
run([llvm / 'llvm-objcopy', '--remove-section=__DATA,__mod_init_func',
     '--globalize-symbol=__GLOBAL__sub_I_ZornHidInput27.cpp', hid_obj, hid_late])

spu_late = OUT / 'ZornSpuClient.late.o'
run([llvm / 'llvm-objcopy', '--remove-section=__DATA,__mod_init_func',
     '--globalize-symbol=__GLOBAL__sub_I_ZornSpuClient.cpp', OUT / 'ZornSpuClient.o', spu_late])

archive = OUT / 'libZornHid27.a'
archive.unlink(missing_ok=True)
run(['xcrun', 'ar', 'rcs', archive, hid_late, spu_late, OUT / 'SensorsHid.o', OUT / 'hid-bindings.o', OUT / 'hid-addresses.o', OUT / 'ZornHidProbe27.o', OUT / 'ZornInputWorker27.o'])
print(f'ZornHid27 ({OS_PROFILE or "ipados-27.0.1-24A446"}): audited {len(hid_slots)}-slot vtable ({len(hid_bindings)} bindings) -> {archive}')
