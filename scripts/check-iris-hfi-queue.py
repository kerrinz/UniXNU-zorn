#!/usr/bin/env python3
"""Exercise the Iris queue against pinned upstream code; optionally compile native objects."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

REPO = Path(__file__).resolve().parents[1]
SOURCE = REPO / 'native/video'
FIRMWARE = REPO / 'native/firmware'


def pin(path):
    return dict(path=str(path), sha256=hashlib.sha256(path.read_bytes()).hexdigest())


def run(command, cwd, log):
    result = subprocess.run(command, cwd=cwd, capture_output=True, text=True)
    log.write_text(result.stdout + result.stderr)
    if result.returncode:
        raise RuntimeError(f'Command failed; see {log}')
    return dict(arguments=command, cwd=str(cwd), log=pin(log), exit=0)


def gen2_reference(out):
    header = (SOURCE / 'upstream/iris_hfi_gen2_packet.h').read_text()
    declarations = header[header.index('struct iris_hfi_header {'):header.index('/**\n * struct iris_hfi_buffer')]
    common = (SOURCE / 'upstream/iris_hfi_common.h').read_text()
    enums = common[common.index('enum hfi_packet_port_type {'):common.index('enum hfi_color_primaries {')]
    defines = (SOURCE / 'upstream/iris_hfi_gen2_defines.h').read_text().replace('#include <linux/types.h>', '')
    body = (SOURCE / 'upstream/iris_hfi_gen2_packet.c').read_text()
    methods = body[body.index('static void iris_hfi_gen2_create_header('):
                   body.index('void iris_hfi_gen2_packet_session_command(')]
    bridge = out / 'upstream-gen2.c'
    bridge.write_text('''// SPDX-License-Identifier: GPL-2.0-only
#include <stdint.h>
#include <string.h>
#include "IrisHfiGen2.h"
typedef uint32_t u32;
typedef uint64_t u64;
typedef uint8_t u8;
''' + declarations + enums + defines + '''
/* Synthetic board settings for byte comparisons; no hardware backend. */
struct qcom_ubwc_cfg_data {
    u32 ubwc_enc_version, highest_bank_bit, max_channels, min_access, swizzle, spread;
};
#define UBWC_SWIZZLE_ENABLE_LVL1 1
#define UBWC_SWIZZLE_ENABLE_LVL2 2
#define UBWC_SWIZZLE_ENABLE_LVL3 4
static int qcom_ubwc_macrotile_mode(const struct qcom_ubwc_cfg_data *c) { return c->max_channels == 8; }
static int qcom_ubwc_min_acc_length_64b(const struct qcom_ubwc_cfg_data *c) { return c->min_access == 64; }
static u32 qcom_ubwc_swizzle(const struct qcom_ubwc_cfg_data *c) { return c->swizzle; }
static u32 qcom_ubwc_bank_spread(const struct qcom_ubwc_cfg_data *c) { return c->spread; }
struct iris_core { const struct qcom_ubwc_cfg_data *ubwc_cfg; u32 header_id, packet_id; };
''' + methods + '''
void upstream_init_packet(void *output, u32 header, u32 packet, const struct iris_hfi_gen2_ubwc *cfg) {
    const struct qcom_ubwc_cfg_data settings = {cfg->enabled, cfg->highest_bank_bit,
        cfg->max_channels, cfg->min_access_length, cfg->swizzle_mask, cfg->bank_spreading};
    struct iris_core core = {&settings, header, packet};
    iris_hfi_gen2_packet_sys_init(&core, output);
}
void upstream_version_packet(void *output, u32 header, u32 packet) {
    struct iris_core core = {0, header, packet};
    iris_hfi_gen2_packet_image_version(&core, output);
}
''')
    return bridge


def mdt_reference(out):
    source = (FIRMWARE / 'upstream/battery-adsp-codecs.c').read_text()
    # Keep the original firmware fixtures and assertions verbatim. The other
    # ADSP codec tests require unrelated drivers and are not part of this run.
    body = source[source.index('static unsigned checks;'):source.index('/* ---- SMEM ---- */')]
    bridge = out / 'upstream-mdt.c'
    bridge.write_text('''// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "QcomMdt.h"
''' + body + '''
size_t upstream_make_elf32(uint8_t *file, int hash, uint32_t flags) {
    return make_elf32(file, hash, flags);
}
void upstream_test_mdt(void) { test_mdt(); }
''')
    return bridge


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--native-recipe', type=Path)
    parser.add_argument('--native-cxx-recipe', type=Path)
    parser.add_argument('--native-kernel-link', type=Path,
                        help='archived exact full-kernel link.command.json for the independent Iris candidate')
    parser.add_argument('--native-window-components', type=Path,
                        help='optional exact native component recipes; installs the Iris CPU window in a separate kernel')
    parser.add_argument('--native-pas', action='store_true',
                        help='test and link PAS loading through the pinned existing SCM backend; no startup hook')
    parser.add_argument('--native-gdsc', action='store_true',
                        help='test and link the native K80 video GDSC register backend; no power/startup owner')
    parser.add_argument('--native-supplies', action='store_true',
                        help='connect video consumers to the existing shared ARC owner; no startup invocation')
    parser.add_argument('--native-clocks', action='store_true',
                        help='share native PLL backend with VIDEOCC and rebuild clock-header users; no startup')
    parser.add_argument('--native-video-ccf', action='store_true',
                        help='enable the native video clock provider and DT-selected pre-firmware board probe')
    parser.add_argument('--native-memory-dir', type=Path,
                        help='prepared iOS26 NativeAdreno backend, verified against SOURCES.json')
    parser.add_argument('--firmware', type=Path,
                        help='optional opaque MBN, must match board/firmware.json')
    args = parser.parse_args()
    if args.native_cxx_recipe and not (args.native_recipe and args.native_memory_dir):
        parser.error('--native-cxx-recipe requires --native-recipe and --native-memory-dir')
    if args.native_kernel_link and not args.native_cxx_recipe:
        parser.error('--native-kernel-link requires --native-cxx-recipe')
    if args.native_window_components and not args.native_kernel_link:
        parser.error('--native-window-components requires --native-kernel-link')
    if args.native_pas and not args.native_window_components:
        parser.error('--native-pas requires --native-window-components')
    if args.native_gdsc and not args.native_kernel_link:
        parser.error('--native-gdsc requires --native-kernel-link')
    if args.native_supplies and not (args.native_gdsc and args.native_window_components):
        parser.error('--native-supplies requires --native-gdsc and --native-window-components')
    if args.native_clocks and not args.native_supplies:
        parser.error('--native-clocks requires --native-supplies')
    if args.native_video_ccf and not args.native_clocks:
        parser.error('--native-video-ccf requires --native-clocks')
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=False)
    provenance = json.loads((SOURCE / 'SOURCES.json').read_text())
    for item in provenance['files']:
        assert pin(SOURCE / item['path'])['sha256'] == item['sha256'], item['path']
    mdt_provenance = json.loads((FIRMWARE / 'SOURCES.json').read_text())
    for item in mdt_provenance['files']:
        assert pin(FIRMWARE / item['path'])['sha256'] == item['sha256'], item['path']
    memory_inputs = []
    if args.native_memory_dir:
        args.native_memory_dir = args.native_memory_dir.resolve(strict=True)
        backend = json.loads((REPO / 'native/ios26-video/SOURCES.json').read_text())
        for name, sha in backend['backend_files'].items():
            item = pin(args.native_memory_dir / name)
            assert item['sha256'] == sha, name
            memory_inputs.append(item)
    scm_inputs, scm_dirs, scm_sources, scm_objects = [], [], [], []
    if args.native_pas:
        scm_manifest = REPO / 'native/ios26-video/SCM-SOURCES.json'
        scm_inputs.append(pin(scm_manifest))
        for component in json.loads(scm_manifest.read_text())['components']:
            recipe_path = (args.native_window_components / component['recipe']).resolve(strict=True)
            recipe = json.loads(recipe_path.read_text())
            sources = [Path(a) for a in recipe['arguments'] if a.endswith(('.cpp', '.S'))]
            assert len(sources) == 1 and sources[0].is_absolute(), component['recipe']
            parent = sources[0].parent
            if str(parent) not in scm_dirs:
                scm_dirs.append(str(parent))
            scm_inputs.append(pin(recipe_path))
            for item in component['files']:
                actual = pin(parent / item['name'])
                assert actual['sha256'] == item['sha256'], item['name']
                scm_inputs.append(actual)
            if sources[0].name in ('ZornGen7ScmRegisters.cpp', 'ZornGen7ScmConvention.cpp'):
                scm_sources.append(str(sources[0]))
            scm_objects.append(recipe['arguments'][recipe['arguments'].index('-o') + 1])
        assert len(scm_sources) == 2
    scm_includes = [arg for path in scm_dirs for arg in ('-I', path)]
    firmware_pin = None
    if args.firmware:
        args.firmware = args.firmware.resolve(strict=True)
        expected = json.loads((SOURCE / 'board/firmware.json').read_text())
        firmware_pin = pin(args.firmware)
        assert firmware_pin['sha256'] == expected['sha256'], 'firmware SHA mismatch'
        assert args.firmware.stat().st_size == expected['bytes'], 'firmware length mismatch'
    upstream = (SOURCE / 'upstream/iris_hfi_queue.c').read_text()
    start = upstream.index('static int iris_hfi_queue_write(')
    end = upstream.index('\nint iris_hfi_queue_cmd_write_locked(')
    header = (SOURCE / 'upstream/iris_hfi_queue.h').read_text()
    begin_struct = header.index('struct iris_hfi_queue_header {')
    end_struct = header.index('\n};', begin_struct) + 3
    bridge = out / 'upstream.c'
    # The upstream function bodies are unchanged. Host-only Linux typedefs and
    # runtime adapter remove dependencies unrelated to the ring algorithm.
    bridge.write_text('''// SPDX-License-Identifier: GPL-2.0-only
#include <stdint.h>
#include <string.h>
#include <errno.h>
typedef uint32_t u32;
typedef uint16_t u16;
typedef uint8_t u8;
#define IFACEQ_QUEUE_SIZE (1024 * 64 * 16)
#define IFACEQ_CORE_PKT_SIZE (1024 * 4)
#define IFACEQ_MSGQ_ID 1
void upstream_barrier(void);
#define mb() upstream_barrier()
''' + header[begin_struct:end_struct] + '''
struct iris_iface_q_info {
    struct iris_hfi_queue_header *qhdr;
    void *kernel_vaddr;
};
''' + upstream[start:end] + '''
/* Synchronous host-only adapter; no concurrent firmware accesses. */
int upstream_write(volatile void *header, void *data, void *packet, u32 bytes) {
    struct iris_iface_q_info q = {(void *)header, data};
    return iris_hfi_queue_write(&q, packet, bytes);
}
int upstream_read(volatile void *header, void *data, void *packet) {
    struct iris_iface_q_info q = {(void *)header, data};
    return iris_hfi_queue_read(&q, packet);
}
''')
    common = SOURCE / 'IrisHfiQueue.c'
    test = SOURCE / 'Test/iris-hfi-queue.c'
    binary = out / 'check'
    commands = [run(['clang', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                     '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                     str(common), str(test), str(bridge), '-o', str(binary)],
                    REPO, out / 'host-build.log'),
                run([str(binary)], REPO, out / 'host-run.log')]
    gen2 = SOURCE / 'IrisHfiGen2.c'
    gen2_test = SOURCE / 'Test/iris-hfi-gen2.c'
    gen2_binary = out / 'check-gen2'
    commands.append(run(['clang', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                         '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                         '-I', str(SOURCE), str(common), str(gen2), str(gen2_test),
                         str(gen2_reference(out)), '-o', str(gen2_binary)],
                        REPO, out / 'gen2-build.log'))
    commands.append(run([str(gen2_binary)], REPO, out / 'gen2-run.log'))
    mdt = FIRMWARE / 'QcomMdt.c'
    loader = SOURCE / 'IrisFirmwareImage.c'
    loader_test = SOURCE / 'Test/iris-firmware.c'
    loader_binary = out / 'check-firmware'
    commands.append(run(['clang', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                         '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                         '-I', str(FIRMWARE), str(mdt), str(loader), str(loader_test),
                         str(mdt_reference(out)), '-o', str(loader_binary)],
                        REPO, out / 'firmware-build.log'))
    commands.append(run([str(loader_binary)] + ([str(args.firmware)] if args.firmware else []),
                        REPO, out / 'firmware-run.log'))
    metadata = REPO / 'native/ios26-video/IrisFirmwareMetadata26.cpp'
    metadata_test = REPO / 'native/ios26-video/Test/firmware-metadata.cpp'
    window = REPO / 'native/ios26-video/IrisFirmwareWindow26.cpp'
    lease = REPO / 'native/ios26-video/ZornIrisWindowLease26.inc'
    lease_test = REPO / 'native/ios26-video/Test/firmware-window-lease.cpp'
    pas = REPO / 'native/ios26-video/IrisFirmwareLoader26.cpp'
    pas_test = REPO / 'native/ios26-video/Test/firmware-pas.cpp'
    gdsc = REPO / 'native/ios26-video/IrisGdsc26.cpp'
    gdsc_inputs = []
    if args.native_gdsc:
        from iris_gdsc_validation import check_gdsc
        gdsc_commands, gdsc_inputs = check_gdsc(REPO, out, run, pin)
        commands.extend(gdsc_commands)
    lease_binary = out / 'check-window-lease'
    commands.append(run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                         '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                         '-I', str(SOURCE / 'board'), str(lease_test), '-o', str(lease_binary)],
                        REPO, out / 'window-lease-build.log'))
    commands.append(run([str(lease_binary)], REPO, out / 'window-lease-run.log'))
    if args.native_memory_dir:
        # Fault injection uses the production class declaration. Only the
        # host fixture supplies allocator/cache methods and IOReturn constants.
        host_headers = out / 'host-headers'
        (host_headers / 'IOKit').mkdir(parents=True)
        (host_headers / 'IOKit/IOTypes.h').write_text('''#pragma once
#include <stdint.h>
typedef int32_t IOReturn;
enum { kIOReturnSuccess=0, kIOReturnBusy=1, kIOReturnBadArgument=2,
       kIOReturnUnsupported=3, kIOReturnNotReady=4, kIOReturnNoMemory=5 };
''')
        (host_headers / 'IOKit/IOLocks.h').write_text('#pragma once\nstruct IORecursiveLock;\n')
        host_objects = []
        for source in (mdt, loader, out / 'upstream-mdt.c'):
            target = out / ('host-' + source.stem + '.o')
            commands.append(run(['clang', '-std=gnu11', '-fsanitize=address,undefined',
                                 '-I', str(FIRMWARE), '-c', str(source), '-o', str(target)],
                                REPO, out / ('host-' + source.stem + '.log')))
            host_objects.append(str(target))
        binary = out / 'check-metadata'
        commands.append(run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                             '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                             '-I', str(host_headers), '-I', str(args.native_memory_dir),
                             str(metadata), str(metadata_test), *host_objects, '-o', str(binary)],
                            REPO, out / 'metadata-build.log'))
        commands.append(run([str(binary)], REPO, out / 'metadata-run.log'))
        if args.native_pas:
            binary = out / 'check-pas'
            commands.append(run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                                 '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                                 '-I', str(host_headers), '-I', str(args.native_memory_dir),
                                 *scm_includes, str(pas), str(pas_test), *scm_sources,
                                 *host_objects, '-o', str(binary)], REPO, out / 'pas-build.log'))
            commands.append(run([str(binary)], REPO, out / 'pas-run.log'))
    native = []
    if args.native_recipe:
        recipe_path = args.native_recipe.resolve(strict=True)
        recipe = json.loads(recipe_path.read_text())
        original = recipe['arguments']
        assert '-c' in original and '-mkernel' in original
        assert 'arm64e' in original and '-xc' in original
        assert '-D' in original and 'ARM64_BOARD_CONFIG_ZORN' in original
        probe = out / 'page-abi.c'
        probe.write_text('#include <mach/vm_param.h>\n'
                         '_Static_assert(PAGE_SIZE == 16384, "K80 CPU page ABI");\n'
                         '_Static_assert(sizeof(void *) == 8, "K80 pointer ABI");\n')
        for source in (common, gen2, mdt, loader, REPO / 'native/ios26-video/IrisHfiMemory26.c', probe):
            target = out / (source.stem + '.o')
            cmd = list(original)
            cmd[cmd.index('-xc') + 1] = str(source)
            cmd[cmd.index('-o') + 1] = str(target)
            for i, value in enumerate(cmd[:-1]):
                if value == '-MF': cmd[i + 1] = str(out / (source.stem + '.d'))
            # Compile under the actual kernel recipe, including its page ABI,
            # headers, PAC target, forced headers and sanitizer configuration.
            native.append(run(cmd, Path(recipe['cwd']), out / (source.stem + '.log')))
            native[-1]['object'] = pin(target)
        extra_objects = []
        if args.native_cxx_recipe:
            cxx_path = args.native_cxx_recipe.resolve(strict=True)
            cxx = json.loads(cxx_path.read_text())
            cmd = list(cxx['arguments'])
            assert '-xc++' in cmd and '-mkernel' in cmd and 'arm64e' in cmd
            cxx_sources = [metadata, window] + ([pas] if args.native_pas else [])
            if args.native_gdsc:
                cxx_sources.append(gdsc)
            for source in cxx_sources:
                cmd = list(cxx['arguments'])
                target = out / (source.stem + '.o')
                cmd[cmd.index('-xc++') + 1] = str(source)
                cmd[cmd.index('-o') + 1] = str(target)
                for i, value in enumerate(cmd[:-1]):
                    if value == '-MF': cmd[i + 1] = str(target.with_suffix('.d'))
                cmd[1:1] = ['-I', str(args.native_memory_dir), *scm_includes]
                native.append(run(cmd, Path(cxx['cwd']), target.with_suffix('.log')))
                native[-1].update(object=pin(target), recipe=pin(cxx_path))
                extra_objects.append(str(target))
        # Relocatable driver link, not a complete kernel or a boot candidate.
        combined = out / 'IrisHfi26.o'
        commands.append(run(['xcrun', '--sdk', 'iphoneos', 'ld', '-r', '-arch', 'arm64e',
                             '-platform_version', 'ios', '26.0', '27.0', '-o', str(combined),
                             str(out / 'IrisHfiQueue.o'), str(out / 'IrisHfiGen2.o'),
                             str(out / 'QcomMdt.o'), str(out / 'IrisFirmwareImage.o'),
                             str(out / 'IrisHfiMemory26.o'), *extra_objects],
                            REPO, out / 'native-link.log'))
        commands[-1]['object'] = pin(combined)
        native.append(dict(recipe=pin(recipe_path), page_size=16384))
    full_link = None
    window_receipts = []
    supply_receipts, supply_inputs = [], []
    clock_receipts, clock_inputs, clock_objects = [], [], []
    native_adt = None
    resources_result = None
    supply_defines = []
    if args.native_video_ccf:
        from iris_native_adt import prepare as prepare_video_adt
        adt, fixture, receipt = prepare_video_adt(out / 'native-adt')
        native_adt = dict(artifact=pin(adt), fixture=pin(fixture), receipt=pin(receipt), selected_for_boot=False)
        supply_defines = ['-DTEST_IRIS_PLL_RAIL=1', '-DIRIS_ADT_FIXTURE="' + str(fixture) + '"']
        from iris_resources_integration import build_resources
        resource_object, resources_result = build_resources(REPO,out,args.native_cxx_recipe.resolve(strict=True),run,pin)
        clock_objects.append(resource_object)
    replacements = {}
    if args.native_window_components:
        from iris_window_integration import compile_window
        replacements, window_receipts = compile_window(REPO, out,
            args.native_window_components.resolve(strict=True), run, pin)
    if args.native_supplies:
        from iris_supply_integration import compile_supplies
        supply_test = REPO / 'native/ios26-video/Test/supply-owner.cpp'
        binary = out / 'check-supplies'
        commands.append(run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                             '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                             *supply_defines,
                             str(supply_test), '-o', str(binary)], REPO, out / 'supplies-build.log'))
        commands.append(run([str(binary)], REPO, out / 'supplies-run.log'))
        supply_replacements, supply_receipts, supply_inputs = compile_supplies(REPO, out,
            args.native_kernel_link.resolve(strict=True), args.native_window_components.resolve(strict=True), run, pin,
            pll_rail=args.native_video_ccf)
        supply_inputs += [pin(p) for p in (supply_test, REPO / 'scripts/iris_supply_integration.py',
            *[REPO / 'native/ios26-video' / n for n in ('IrisSupplyMethods26.inc',
                'IrisSupplyStorage26.inc', 'IrisSupplyOwner26.inc')])]
        if args.native_video_ccf:
            supply_inputs += [pin(REPO/'native/ios26-video'/n) for n in
                ('IrisPllRailMethods26.inc','IrisPllRailStorage26.inc','IrisPllRailOwner26.inc','ADT-SOURCES.json')]
            startup = REPO / 'native/ios26-video/Test/startup.cpp'
            binary = out / 'check-iris-startup'
            commands.append(run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
                                 '-fsanitize=address,undefined', '-I', str(REPO / 'native/ios26'),
                                 str(startup), '-o', str(binary)],
                                REPO, out / 'startup-build.log'))
            commands.append(run([str(binary)], REPO, out / 'startup-run.log'))
            supply_inputs.extend(pin(path) for path in [startup, *sorted(startup.parent.parent.glob('IrisStartup*.inc'))])
            supply_inputs += [pin(REPO/'scripts/iris_native_adt.py')]
        assert not replacements.keys() & supply_replacements.keys()
        replacements.update(supply_replacements)
    if args.native_clocks:
        from iris_clock_integration import compile_clocks
        clock_replacements, clock_receipts, clock_inputs, clock_object, clock_host = compile_clocks(REPO, out,
            args.native_kernel_link.resolve(strict=True), args.native_window_components.resolve(strict=True),
            replacements, args.native_cxx_recipe.resolve(strict=True), run, pin, video_ccf=args.native_video_ccf)
        replacements.update(clock_replacements)
        clock_objects.extend(clock_object)
    if args.native_kernel_link:
        link_path = args.native_kernel_link.resolve(strict=True)
        link = json.loads(link_path.read_text())
        command = list(link['arguments'])
        list_index = command.index('-filelist') + 1
        old_list = Path(command[list_index])
        old_objects = old_list.read_text().splitlines()
        assert str(combined) not in old_objects
        # This native kernel already contains the shared houji MDT backend.
        # Keep that one definition; do not duplicate it from the standalone
        # partial-link object. Require matching public source and header ABI.
        existing_mdt = [p for p in old_objects if Path(p).name == 'QcomMdt.o']
        assert len(existing_mdt) == 1, 'expected one existing shared MDT backend'
        existing_source = args.native_memory_dir.parent / 'battery'
        for name in ('QcomMdt.c', 'QcomMdt.h'):
            assert pin(existing_source / name)['sha256'] == pin(FIRMWARE / name)['sha256']
        added = [str(out / (name + '.o')) for name in ('IrisHfiQueue', 'IrisHfiGen2',
                 'IrisFirmwareImage', 'IrisHfiMemory26', 'IrisFirmwareMetadata26')]
        if replacements:
            baseline = old_objects + [a for a in command if a.endswith(('.o', '.cpo'))]
            assert all(baseline.count(p) == 1 for p in replacements), 'replacement object mismatch'
            old_objects = [replacements.get(p, p) for p in old_objects]
            command = [replacements.get(p, p) for p in command]
            added.append(str(out / 'IrisFirmwareWindow26.o'))
        if args.native_pas:
            baseline_objects = old_objects + [a for a in command if a.endswith(('.o', '.cpo'))]
            assert all(baseline_objects.count(p) == 1 for p in scm_objects), 'SCM backend link mismatch'
            added.append(str(out / 'IrisFirmwareLoader26.o'))
        if args.native_gdsc:
            added.append(str(out / 'IrisGdsc26.o'))
        added += clock_objects
        new_list = out / 'kernel.filelist'
        new_list.write_text('\n'.join([*old_objects, *added]) + '\n')
        command[list_index] = str(new_list)
        kernel = out / 'kernel-link-only.macho'
        command[command.index('-o') + 1] = str(kernel)
        link_inputs = dict.fromkeys(old_objects + added + [a for a in command if a.endswith(('.o', '.cpo', '.a'))])
        # Retain exact inputs to this link; no old result is promoted to new validation.
        link_receipt = dict(baseline_command=pin(link_path), baseline_filelist=pin(old_list),
                            inputs=[pin(Path(p)) for p in link_inputs],
                            arguments=command, cwd=str(out))
        (out / 'kernel-link-command.json').write_text(json.dumps(link_receipt, indent=2) + '\n')
        commands.append(run(command, out, out / 'kernel-link.log'))
        commands.append(run(['xcrun', 'nm', '-u', str(kernel)], REPO, out / 'kernel-undefined.log'))
        assert not (out / 'kernel-undefined.log').read_text().strip(), 'unresolved kernel symbols'
        if args.native_video_ccf:
            from iris_supply_integration import dependency_paths, effective, overlays
            board, = [Path(p) for p in link_inputs if Path(p).name == '1374-ZornGen7DarwinBoardOwner.cpo']
            board_args = json.loads(Path(str(board) + '.command.json').read_text())['arguments']
            owner = effective(board_args[board_args.index('-xc++') + 1], overlays(board_args))
            assert owner == out / 'supplies/ZornGen7DarwinBoardOwner.cpp'
            assert 'if (!client) board.scheduleIrisProbeLocked26();' in owner.read_text()
            required = {'IrisStartupOwner26.inc', 'IrisStartupSequence26.inc', 'IrisInterfaceGraph26.inc'}
            assert required.issubset({p.name for p in dependency_paths(board_args)})
            serial, = [Path(p) for p in link_inputs if Path(p).name == '1230-ZornUfsOwner26.cpo']
            serial_args = json.loads(Path(str(serial) + '.command.json').read_text())['arguments']
            assert effective(serial_args[serial_args.index('-xc++') + 1], overlays(serial_args)) == out / 'clocks/ZornUfsOwner26.cpp'
            assert 'IrisProbeSerial26.h' in {p.name for p in dependency_paths(serial_args)}
        full_link = dict(kernel=pin(kernel), recipe=pin(out / 'kernel-link-command.json'),
                         undefined_symbols=0, startup_connected=bool(args.native_video_ccf),
                         firmware_started=False, boot_package_created=False)
    inputs = [pin(p) for p in (Path(__file__).resolve(), common,
              SOURCE / 'IrisHfiQueue.h', test, SOURCE / 'SOURCES.json',
              gen2, SOURCE / 'IrisHfiGen2.h', gen2_test,
              mdt, FIRMWARE / 'QcomMdt.h', FIRMWARE / 'SOURCES.json',
              loader, SOURCE / 'IrisFirmwareImage.h', loader_test,
              SOURCE / 'board/ZornIrisResources.h', SOURCE / 'board/firmware.json',
              metadata, metadata.with_suffix('.h'), metadata_test,
              window, window.with_suffix('.h'), lease, lease_test,
              REPO / 'scripts/iris_window_integration.py',
              REPO / 'native/ios26-video/SOURCES.json',
              REPO / 'native/ios26-video/IrisHfiMemory26.c')]
    if args.native_pas:
        inputs.extend(pin(p) for p in (pas, pas.with_suffix('.h'), pas_test))
    if args.native_gdsc:
        inputs.extend(pin(p) for p in (gdsc, gdsc.with_suffix('.h')))
    result = dict(passed=True, scope='shared queue, Gen2 protocol, opaque firmware staging and optional native compile/link; no device execution',
                  inputs=inputs, upstream=provenance, mdt_upstream=mdt_provenance,
                  firmware=firmware_pin, commands=commands, native=native,
                  memory_inputs=memory_inputs,
                  scm_inputs=scm_inputs, pas_connected_to_startup=False,
                  gdsc_inputs=gdsc_inputs, gdsc_connected_to_power_owner=bool(args.native_video_ccf),
                  controller_power_called_by_board_probe=bool(args.native_video_ccf),
                  controller_power_called_by_vpu_startup=False,
                  supply_integration=supply_receipts, supply_inputs=supply_inputs,
                  supply_connected_to_startup=bool(args.native_video_ccf),
                  native_adt=native_adt,
                  resource_owner=resources_result,
                  clock_integration=clock_receipts, clock_inputs=clock_inputs,
                  clock_provider_or_startup_connected=bool(args.native_video_ccf),
                  clock_connection=dict(
                      gcc_video_axi_provider_in_existing_graph=bool(args.native_video_ccf),
                      interface_consumer_and_power_methods=bool(args.native_video_ccf),
                      interface_power_called_by_startup=bool(args.native_video_ccf),
                      video_pll_registration_method=bool(args.native_video_ccf),
                      video_pll_registration_called_by_startup=bool(args.native_video_ccf),
                      vpu_startup=False),
                  full_link=full_link,
                  window_integration=window_receipts,
                  phone_access=False, hardware_qualified=False, decoder_connected=False)
    (out / 'result.json').write_text(json.dumps(result, indent=2) + '\n')
    print((out / 'host-run.log').read_text().strip())
    print((out / 'gen2-run.log').read_text().strip())
    print((out / 'firmware-run.log').read_text().strip())
    print((out / 'window-lease-run.log').read_text().strip())
    if args.native_memory_dir:
        print((out / 'metadata-run.log').read_text().strip())
    if args.native_pas:
        print((out / 'pas-run.log').read_text().strip())
    if args.native_gdsc:
        print((out / 'gdsc-run.log').read_text().strip())
    if args.native_supplies:
        print((out / 'supplies-run.log').read_text().strip())
    if args.native_clocks:
        print('passed: original GPU/new GPU/video PLL exact native trace comparison and board configurations')
    print(f'native_objects={len(native)-1 if native else 0}; receipt={out / "result.json"}')


if __name__ == '__main__':
    main()
