#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build the SM8650 USB2 archive with the UniXNU-fuxi V57AP ABI recipe."""
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
from pathlib import Path

from zorn_xnu_compile import compile_from_record, load_recipe

ROOT = Path.cwd()
DEVICE = Path(os.environ.get('UNIXNU_DEVICE') or
              json.loads((ROOT.parents[1] / 'state.json').read_text())['device']).resolve()
OUT = ROOT / 'build/zorn-usb27'
BOARD = DEVICE / 'native/usb27'
POLICY = DEVICE / 'scripts/policies/ios-27.0.1-24A446-v57ap'
sys.path.insert(0, str(ROOT / 'scripts'))
from kernel_target import ARCH, IOS_VERSION, TRIPLE, check_object

# Verify the staged source even when unixnu materializes a tree without .git.
FEED_FILES = {
    'QcomDwc3.cpp': '47400455472e05dd7a5b52d37930eba25547478bb14496ef1af6f90ee6c42866',
    'QcomEusb2Phy.h': 'd061febf49f6548cec0ff8ae1cd2f79295c5a9fc75fd97c6e2bcddb3641a6191',
    'QcomUcsi.h': 'ad9beb1a63a07798db3e00c275d86d03b9ad684ad808556f098361cae0c4fe6b',
}
KERNEL_VA_FLOOR = 0xFFFFFE000AA00000

# All 13 IOService base slots overridden by V57AP AppleUSBXDCI / IOUSBDeviceController
# (verified by PAC SipHash discriminator against usb-xdci-24A446-v57ap.json).
XDCI_BASE_OVERRIDES = [
    (14, 0xEDC5, 'void free() override;'),
    (21, 0x43AA, 'bool init(OSDictionary *dictionary = nullptr) override;'),
    (44, 0x7C85, 'IOReturn setProperties(OSObject *properties) override;'),
    (86, 0x3C68, 'bool start(IOService *provider) override;'),
    (87, 0xB085, 'void stop(IOService *provider) override;'),
    (94, 0x5EC5, 'bool terminate(IOOptionBits options = 0) override;'),
    (111, 0x638E, 'IOWorkLoop *getWorkLoop() const override;'),
    (117, 0x0988, 'IOReturn callPlatformFunction(const OSSymbol *functionName, bool waitForFunction, void *param1, void *param2, void *param3, void *param4) override;'),
    (155, 0x699E, 'IOReturn setPowerState(unsigned long powerStateOrdinal, IOService *whatDevice) override;'),
    (156, 0x2B52, 'unsigned long maxCapabilityForDomainState(IOPMPowerFlags domainState) override;'),
    (157, 0xF40E, 'unsigned long initialPowerStateForDomainState(IOPMPowerFlags domainState) override;'),
    (159, 0x0F88, 'IOReturn powerStateWillChangeTo(IOPMPowerFlags capabilities, unsigned long stateNumber, IOService *whatDevice) override;'),
    (160, 0x8700, 'IOReturn powerStateDidChangeTo(IOPMPowerFlags capabilities, unsigned long stateNumber, IOService *whatDevice) override;'),
]

# Derived QcomDwc3Xdci override signatures (slot -> (macro, ret, params, mangled_arg_suffix, is_pure)).
XDCI_NAMED_SLOTS = {
    179: ('XDCI_KEEP_CONFIGURATIONS', 'bool', '', 'v', True),
    227: ('XDCI_DESIRED_POWER', 'uint32_t', '', 'v', False),
    267: ('XDCI_TRANSPORT_ACTIVE', 'bool', '', 'v', True),
    268: ('XDCI_POWER_ON', 'IOReturn', '', 'v', True),
    269: ('XDCI_POWER_OFF', 'IOReturn', '', 'v', True),
    270: ('XDCI_PARAMETERS', 'void', '', 'v', True),
    275: ('XDCI_CONTROLLER_RESET', 'IOReturn', '', 'v', False),
    277: ('XDCI_PERIODIC_USAGE', 'uint32_t', '', 'v', True),
    278: ('XDCI_PERIODIC_SET', 'void', 'uint32_t', 'j', True),
}


def require(ok, msg):
    if not ok:
        raise SystemExit(msg)


def run(cmd, **kw):
    if kw.get('text') and 'stdout' not in kw and not kw.get('capture_output'):
        kw['stdout'] = subprocess.PIPE
    return subprocess.run([str(x) for x in cmd], check=True, **kw).stdout


def llvm_bin():
    for base in (Path('/opt/homebrew/opt/llvm/bin'), Path('/usr/local/opt/llvm/bin')):
        if (base / 'llvm-objcopy').is_file():
            return base
    found = shutil.which('llvm-objcopy')
    require(found, 'llvm-objcopy not found')
    return Path(found).parent


def discriminator(name):
    """clang ptrauth_string_discriminator: SipHash-2-4 with Apple's fixed key, mod 0xffff + 1."""
    mask = (1 << 64) - 1
    rotl = lambda x, b: ((x << b) | (x >> (64 - b))) & mask  # noqa: E731
    key = bytes([0xB5, 0xD4, 0xC9, 0xEB, 0x79, 0x10, 0x4A, 0x79, 0x6F, 0xEC, 0x8B, 0x1B, 0x42, 0x87, 0x81, 0xD4])
    k0, k1 = struct.unpack('<2Q', key)
    v = [0x736F6D6570736575 ^ k0, 0x646F72616E646F6D ^ k1, 0x6C7967656E657261 ^ k0, 0x7465646279746573 ^ k1]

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
    v[3] ^= b; rounds(2); v[0] ^= b; v[2] ^= 0xFF; rounds(4)
    return (v[0] ^ v[1] ^ v[2] ^ v[3]) % 0xFFFF + 1


def macho(data):
    magic, cpu, _, _, count = struct.unpack_from('<5I', data)
    require(magic == 0xFEEDFACF and cpu == 0x100000C, 'arm64e Mach-O object')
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
                sections.append({'name': data[at:at + 16].rstrip(b'\0').decode(), 'va': va, 'size': length,
                                 'fileoff': fileoff, 'command_offset': at})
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
                            found[bits & 0xFFFFFF][0],
                            struct.unpack_from('<Q', data, sec['fileoff'] + offset)[0],
                        )
    return [entries.get(va + 16 + i * 8) for i in range(count)]


def emit_xdci_header(abi, dst):
    """Emit OriginalUsbXdciABI.h with exact V57AP 24A446 AppleUSBXDCI layout and PAC diversities."""
    slots = [(int(t, 16), int(d, 16)) for t, d in abi['slots']]
    base_slots = int(abi['base_slots'])
    inst_size = int(abi['instance_size'], 16)
    pure_target = int(abi['pure_target'], 16)
    slot_idents = abi['slot_idents']

    require(base_slots == 168 and len(slots) == 280 and inst_size == 0x2650,
            f'Unexpected AppleUSBXDCI ABI geometry: base={base_slots}, slots={len(slots)}, size={inst_size:#x}')

    # Verify all 13 IOService override slots match fixture diversities and are non-kernel entries.
    base_override_set = {s for s, _, _ in XDCI_BASE_OVERRIDES}
    for s, want_div, _ in XDCI_BASE_OVERRIDES:
        require(slots[s][1] == want_div, f'XDCI base slot {s}: diversity {slots[s][1]:#x} != {want_div:#x}')
        require(slots[s][0] < KERNEL_VA_FLOOR, f'XDCI base slot {s}: expected kext target, got {slots[s][0]:#x}')
    for s in range(base_slots):
        if s in (0, 1, 7) or s in base_override_set:
            continue
        require(slots[s][0] >= KERNEL_VA_FLOOR,
                f'XDCI base slot {s} ({slots[s][0]:#x}) overrides IOService but is missing from XDCI_BASE_OVERRIDES')

    lines = [
        '// Auto-generated from usb-xdci-24A446-v57ap.json for V57AP iOS 27.0.1 (24A446).',
        '#pragma once',
        '#include <IOKit/IOService.h>',
        '#include <stdint.h>',
        '',
        '#pragma clang diagnostic push',
        '#pragma clang diagnostic ignored "-Woverloaded-virtual"',
        '',
    ]

    # Macro definitions for QcomDwc3Xdci overrides.
    for slot_idx in sorted(XDCI_NAMED_SLOTS):
        macro, _, _, _, _ = XDCI_NAMED_SLOTS[slot_idx]
        ident = slot_idents[str(slot_idx)]
        lines.append(f'#define {macro} {ident}')

    lines += [
        '',
        'class AppleUSBXDCI : public IOService {',
        '    OSDeclareDefaultStructors(AppleUSBXDCI)',
        f'    unsigned char _apple_usb_xdci_pad[{inst_size:#x} - sizeof(IOService)];',
        'public:',
    ]
    for _, _, decl in XDCI_BASE_OVERRIDES:
        lines.append(f'    {decl}')

    for idx in range(base_slots, len(slots)):
        ident = slot_idents[str(idx)]
        tgt, want_div = slots[idx]
        if idx in XDCI_NAMED_SLOTS:
            _, ret, params, suf, want_pure = XDCI_NAMED_SLOTS[idx]
            require((tgt == pure_target) == want_pure, f'XDCI slot {idx}: pure mismatch')
        else:
            ret, params, suf, want_pure = 'void', '', 'v', False
            require(tgt != pure_target, f'XDCI slot {idx}: unexpected pure virtual slot')
        mangled = f'_ZN12AppleUSBXDCI{len(ident)}{ident}E{suf}'
        got_div = discriminator(mangled)
        require(got_div == want_div, f'XDCI slot {idx} ({mangled}): div {got_div:#x} != {want_div:#x}')
        pure_suffix = ' = 0' if want_pure else ''
        lines.append(f'    virtual {ret} {ident}({params}){pure_suffix};  // slot {idx} (div {want_div:#06x})')

    lines += [
        '};',
        'static_assert(sizeof(IOService) == 0x88, "IOService ABI size changed");',
        f'static_assert(sizeof(AppleUSBXDCI) == {inst_size:#x}, "AppleUSBXDCI ABI size changed");',
        '',
        '#pragma clang diagnostic pop',
        '',
    ]
    dst.write_text('\n'.join(lines))


def bind_xdci_abi(obj_path, abi, ios_sdk):
    slide = int(abi['collection_slide'], 16)
    slots = [(int(t, 16), int(d, 16)) for t, d in abi['slots']]
    base_slots = int(abi['base_slots'])
    pure_target = int(abi['pure_target'], 16)
    bindings = {n: int(v, 16) + slide for n, v in abi['bindings'].items()}
    data_syms = {'__ZN12AppleUSBXDCI10gMetaClassE', '__ZTV12AppleUSBXDCI'}

    raw = obj_path.read_bytes()
    found = object_symbols(raw)
    vtables = [n for n, _, k in found if n.startswith('__ZTV') and k != 1 and '9MetaClassE' not in n]
    require(sorted(vtables) == ['__ZTV11QcomDwc3Nub', '__ZTV12QcomDwc3Xdci'],
            f'Unexpected USB vtables in {obj_path.name}: {vtables}')

    xdci_vt = '__ZTV12QcomDwc3Xdci'
    entries = object_vtable(raw, found, xdci_vt, len(slots) + 1)
    require(all(entries[:len(slots)]) and not entries[len(slots)],
            f'{xdci_vt}: expected exactly {len(slots)} AppleUSBXDCI vtable entries')

    own_prefixes = ('__ZN12QcomDwc3Xdci', '__ZNK12QcomDwc3Xdci')
    base_token = '12AppleUSBXDCI'
    slot_of = {}
    for i, (name, word) in enumerate(entries[:len(slots)]):
        require(
            word >> 63 and (word >> 48) & 1 and ((word >> 49) & 3) == 0 and ((word >> 32) & 0xFFFF) == slots[i][1],
            f'{xdci_vt} slot {i} ({name}) signed with original diversity {slots[i][1]:#x}',
        )
        if name.startswith(own_prefixes):
            continue
        if slots[i][0] < KERNEL_VA_FLOOR:
            require(base_token in name,
                    f'{xdci_vt} slot {i} ({name}) fell back to kernel instead of AppleUSBXDCI ({slots[i][0]:#x})')
            require(slots[i][0] != pure_target,
                    f'{xdci_vt} slot {i} ({name}) is an unimplemented pure virtual slot')
            require(slot_of.setdefault(name, i) == i, f'{name}: maps to one vtable slot')
            require(bindings.setdefault(name, slots[i][0] + slide) == slots[i][0] + slide,
                    f'{xdci_vt} slot {i} ({name}) matches original entry {slots[i][0]:#x}')
        else:
            require(i < base_slots and base_token not in name,
                    f'{xdci_vt} slot {i} ({name}) expected kernel IOService method')

    # Verify all undefined AppleUSBXDCI symbols used by QcomDwc3.o (including direct super:: calls like
    # AppleUSBXDCI::XDCI_DESIRED_POWER and AppleUSBXDCI::XDCI_CONTROLLER_RESET) are bound.
    by_diversity = {}
    for i, (_, d) in enumerate(slots):
        by_diversity.setdefault(d, []).append(i)
    undef_xdci = {n for n, _, k in found if k == 1 and base_token in n}
    for name in sorted(undef_xdci - set(bindings)):
        matches = by_diversity.get(discriminator(name[1:]), [])
        require(len(matches) == 1, f'{name}: expected 1 AppleUSBXDCI slot matching discriminator')
        slot = matches[0]
        require(slots[slot][0] != pure_target, f'{name}: direct call to pure virtual slot {slot}')
        bindings[name] = slots[slot][0] + slide

    asm_text, asm_addresses = '.text\n.p2align 2\n', ''
    for name, va in sorted(bindings.items()):
        if name in data_syms:
            asm_addresses += f'.globl {name}\n.set {name}, {va:#x}\n'
        else:
            asm_addresses += f'.globl {name}.original\n.set {name}.original, {va:#x}\n'
            asm_text += f'.globl {name}\n{name}:\n bti c\n b {name}.original\n'

    (OUT / 'usb-xdci-bindings.S').write_text(asm_text)
    (OUT / 'usb-xdci-addresses.S').write_text(asm_addresses)
    objs = []
    for stem in ('usb-xdci-bindings', 'usb-xdci-addresses'):
        run(['xcrun', 'clang', '-target', TRIPLE, '-mkernel', '-isysroot', ios_sdk, '-c',
             OUT / f'{stem}.S', '-o', OUT / f'{stem}.o'])
        objs.append(OUT / f'{stem}.o')
    return bindings, slots, objs



def staged_feed():
    candidates = [ROOT / 'feeds/QcomDwc3', ROOT / 'drivers/QcomDwc3']
    for parent in (ROOT, *ROOT.parents[:4]):
        candidates.extend(sorted((parent / 'feeds').glob('QcomDwc3-*')))
    for path in candidates:
        if all((path / name).is_file() and hashlib.sha256((path / name).read_bytes()).hexdigest() == digest
               for name, digest in FEED_FILES.items()):
            return path
    raise SystemExit('Missing pinned QcomDwc3 (7a21e1b4). Run unixnu fetch for the iOS 27 profile.')


def stage_device(feed):
    """Keep the official IRQ nub, XDCI subclass and publication, omit SM8550 and host code."""
    source = (feed / 'QcomDwc3.cpp').read_text()

    def section(start, end):
        require(source.count(start) == 1, f'QcomDwc3 anchor changed: {start}')
        offset = source.index(start)
        return source[offset:source.index(end, offset)]

    classes = section('class QcomDwc3Nub;', 'Region gGlobals, gXhciRegs;')
    classes = classes.replace('static volatile bool gDeviceStackAllowed = true;',
                              'static volatile bool gDeviceStackAllowed = false;')
    classes = classes.replace('static void observeDeviceIrq(QcomDwc3Nub *nub);', '')
    classes = classes.replace('        observeDeviceIrq(self);', '')
    publish = section('        OSData *zero = OSData::withBytes(', '        gDeviceNub = nub;')
    (OUT / 'ZornUsbPublish27.inc').write_text(publish)
    cpp = OUT / 'QcomDwc3.cpp'
    cpp.write_text('// SPDX-License-Identifier: BSD-2-Clause-Patent\n'
                   '#include "ZornUsbPlatform27.cpp"\n' + classes + '#include "ZornUsbDevice27.inc"\n')
    return cpp


def main():
    require(ARCH == 'arm64e' and IOS_VERSION.startswith('27.') and
            os.environ.get('UNIXNU_IPSW_BUILD', '24A446') == '24A446', 'Expected arm64e V57AP 24A446')
    OUT.mkdir(parents=True, exist_ok=True)
    archive = OUT / 'libZornUsb27.a'
    archive.unlink(missing_ok=True)
    feed = staged_feed()
    abi = json.loads((POLICY / 'usb-xdci-24A446-v57ap.json').read_text())
    policy = json.loads((POLICY / 'zorn-prelink-regression.json').read_text())
    require(abi['kernelcache_sha256'] == policy['kernelcache_sha256'], 'XDCI profile mismatch')
    emit_xdci_header(abi, OUT / 'OriginalUsbXdciABI.h')
    recipe = load_recipe('build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837/iokit/DEVELOPMENT/IOPlatformExpert.cpo.json')
    flags = ['-I' + str(path) for path in (OUT, BOARD, feed)]
    obj = OUT / 'QcomDwc3.o'
    compile_from_record(recipe, stage_device(feed), obj, flags)
    sdk = run(['xcrun', '--sdk', 'iphoneos', '--show-sdk-path'], text=True).strip()
    bindings, slots, objects = bind_xdci_abi(obj, abi, sdk)
    late = OUT / 'QcomDwc3.late.o'
    run([llvm_bin() / 'llvm-objcopy', '--remove-section=__DATA,__mod_init_func',
         '--globalize-symbol=__GLOBAL__sub_I_QcomDwc3.cpp', obj, late])
    data = late.read_bytes()
    require(any(n == '__GLOBAL__sub_I_QcomDwc3.cpp' and k == 15 for n, _, k in object_symbols(data)),
            'Missing deferred QcomDwc3 initializer')
    require(all(s['name'] != '__mod_init_func' for seg in macho(data)['segments'] for s in seg['sections']),
            'Unexpected eager USB initializer')
    probe = OUT / 'ZornUsbProbe27.o'
    compile_from_record(recipe, BOARD / 'ZornUsbProbe27.cpp', probe, flags)
    objects.extend([late, probe])
    for path in objects:
        check_object(path.read_bytes(), path.name)
    run(['xcrun', 'ar', 'rcs', archive, *objects])
    print(f'ZornUsb27: {len(bindings)} bindings, {len(slots)} XDCI slots verified, {archive}')


if __name__ == '__main__':
    main()
