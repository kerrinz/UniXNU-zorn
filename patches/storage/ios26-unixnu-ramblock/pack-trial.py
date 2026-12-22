#!/usr/bin/env python3
"""Package and verify a transient K80 RamBlock trial."""
import argparse
import os
import plistlib
import gzip
import hashlib
from pathlib import Path
import re
import runpy
import shutil
import stat
import struct
import subprocess
import sys
import tempfile
import tomllib
import uuid

HERE = Path(__file__).resolve().parent
DATA = runpy.run_path(str(HERE / 'data-size.py'))
BUILD = runpy.run_path(str(HERE / 'link-startup.py'))
BOOT_ARGUMENTS = runpy.run_path(str(HERE / 'builtin-bootargs.py'))
SHARED_DATA = runpy.run_path(str(HERE / 'shared-data-bootargs.py'))
PROJECT = BUILD['REPO'].parent
UEFI = PROJECT / 'uefi-zorn'
PREFIX = 'EFI/UniXNU'
KERNEL = PREFIX + '/Payloads/kernel.macho'
ADT = KERNEL + '.adt'
MENU = PREFIX + '/unixnu.toml'
INITRD = 'Payloads/data.dbr'


def require(condition, message):
    if not condition:
        raise ValueError(message)


def pinned(record):
    path = Path(record['path']).resolve(strict=True)
    require(BUILD['file_pin'](path)['sha256'] == record['sha256'], f'Input changed: {path}')
    return path


def check_native_metal_trust(trial, link, extra_hashes):
    filelist = trial / 'link.filelist'
    if link.get('filelist'):
        require(pinned(link['filelist']) == filelist, 'Unexpected kernel file list')
    elif not filelist.exists():
        return None
    objects = [Path(line) for line in filelist.read_text().splitlines()]
    metal = [obj for obj in objects if obj.name == 'ZornMetalBundleData.o' and obj.parent.name == 'native-metal-r3']
    if not metal:
        return None
    require(len(metal) == 1, 'Expected one Route 3 Metal object')
    required = {
        '4d2ea4bf3d0267ee816bb36a8ad9a8fde536647a',
        '56b698fb093c563fd163e8133d472180a61910b6',
        '85498db678584eb198277f128b20e1ac9798056c',
        'db7a2299cadc07f516b89313f5f70c4ef0d36e13',
        'e890d0cfab16e7a3c56d1c7c643d2d2f608e411d',
    }
    require(required.issubset(extra_hashes), 'Missing 23G90 stock app CDHashes for NativeMetal')
    binaries = {'metal': metal[0].parent / 'NativeAdrenoMetal.bundle/NativeAdrenoMetal'}
    for obj in objects:
        if obj.name == 'ZornPosterInitData.o':
            binaries['poster'] = obj.parent / 'libzornposter26.dylib'
    if (trial / 'source/ZornAudioBundle26.h').is_file():
        binaries['audio'] = PROJECT / 'out/zorn/ios26-stock-app-scan-inputs-23g90/zorn-audio-hal/ZornAudio.driver/ZornAudio'
    kernel = pinned(link['kernel']).read_bytes()
    evidence = {}
    for role, binary in binaries.items():
        subprocess.run(['codesign', '--verify', '--strict', binary], check=True)
        detail = subprocess.check_output(['codesign', '--display', '--verbose=4', binary],
                                         stderr=subprocess.STDOUT, text=True)
        match = re.search(r'^CDHash=([0-9a-f]{40})$', detail, re.M)
        require(match and match[1] in extra_hashes, f'Missing or stale {role} CDHash')
        require(kernel.count(binary.read_bytes()) == 1, f'Linked {role} differs from signed input')
        evidence[role] = dict(**BUILD['file_pin'](binary), cdhash=match[1])
        required.add(match[1])
    require(sorted(required) == extra_hashes, 'Unexpected NativeMetal CDHash set')
    return dict(binaries=evidence, cdhashes=extra_hashes)


def verify_stock_root_cache(overlay, hfs_init=None):
    composition = BUILD['read_json'](pinned(overlay['composition']))
    if hfs_init and 'retained_apfs_init' in composition:
        raise ValueError('HFSX receipt cannot select an APFS root composition')
    init = BUILD['read_json'](pinned(hfs_init or composition['retained_apfs_init']))
    require(init.get('retained_apfs', False) is (hfs_init is None)
            and not init.get('isolated_migration') and init['init'] == composition['init']
            and composition['candidate'] == overlay['candidate']
            and composition.get('passed') is True and composition.get('filesystem_verified') is True
            and composition.get('root_installed') is False, 'Expected the verified persistent PID 1 root')
    root = pinned(composition['candidate'])
    require(not root.stat().st_mode & 0o222, 'Expected an immutable candidate root')
    stock = runpy.run_path(str(HERE.with_name('ios26-stock-app-view') / 'restore-stock-launchd-cache.py'))
    stage = runpy.run_path(str(BUILD['REPO'] / 'patches/gpu/ios26-screen-probe-foreground446/stage-root.py'))
    with tempfile.TemporaryDirectory() as directory:
        with stage['donor_image'](root, Path(directory).resolve() / 'root') as mount:
            cache, _ = stage['require_path'](mount, stock['CACHE'])
            signature = mount / stock['SIGNATURE']
            info = signature.stat()
            # The reviewed K80 root carries the detached signature as root:admin.
            require(signature.resolve(strict=True) == signature and stat.S_ISREG(info.st_mode)
                    and (info.st_uid, info.st_gid, stat.S_IMODE(info.st_mode)) == (0, 80, 0o644),
                    'The detached signature metadata differs from the retained root')
            pid1, _ = stage['require_path'](mount, 'redwood/sbin/init')
            require(BUILD['file_pin'](cache)['sha256'] == stock['CACHE_SHA256']
                    and BUILD['file_pin'](signature)['sha256'] == stock['SIGNATURE_SHA256']
                    and BUILD['file_pin'](pid1)['sha256'] == init['init']['sha256'],
                    'Persistent root contains a different cache, detached signature or PID 1')
            stock['verify_signature'](cache, signature)
            if hfs_init:
                template, _ = stage['require_path'](mount, 'redwood/etc/var.skel')
                pref = '/var/mobile/Library/Preferences/com.apple.purplebuddy.plist'
                destination = '/private' + pref
                entries = [row.split('\t') for row in template.read_text().splitlines()]
                matches = [row for row in entries if len(row) > 4 and row[4] == destination]
                require(matches == [['f', '644', '501', '501', destination, pref]],
                        'PID 1 template does not select the mobile Setup preference')
                buddy, _ = stage['require_path'](mount, 'redwood' + pref)
                settings = plistlib.loads(buddy.read_bytes())
                require(all(settings.get(key) is True for key in ('SetupDone', 'SetupFinishedAllSteps')),
                        'Expected both Setup completion settings in the first-boot template')
                template_hash = BUILD['file_pin'](template)['sha256']
                buddy_hash = BUILD['file_pin'](buddy)['sha256']
    result = dict(composition=overlay['composition'], root_sha256=composition['candidate']['sha256'],
                  cache_sha256=stock['CACHE_SHA256'], signature_sha256=stock['SIGNATURE_SHA256'])
    if hfs_init:
        result.update(pid1=hfs_init, template_sha256=template_hash, buddy_sha256=buddy_hash)
    return result


def verify_apfs_root_cache(overlay):
    return verify_stock_root_cache(overlay)


def verify_keystore_output(record):
    if not record:
        return  # Historical builds do not claim this fix.
    profile = BUILD['REPO'] / 'profiles/os/ios-26.6.2-23G90/native-release.json'
    entries = [entry for entry in BUILD['read_json'](profile)['kernel_patches']
               if entry['source'] == 'iokit/Kernel/MiniAppleKeyStore.cpp']
    require(entries == [record['patch']], 'KeyStore output patch differs from selected profile')
    pinned(dict(path=str(BUILD['REPO'] / record['patch']['patch']),
                sha256=record['patch']['patch_sha256']))
    pinned(record['source'])
    require(record['source']['sha256'] == record['patch']['result_sha256'],
            'KeyStore patched source differs from selected result')


def extract(fat, member):
    return subprocess.check_output(['mcopy', '-i', fat, '::/' + member, '-'])


def stock_cache_development_args(arguments, omit_keepsyms=False):
    """Opt-in normal-boot cache control; preserve every platform/watchdog argument."""
    tokens = arguments.split()
    require(tokens.count('rootdev=md0') == 1 and
            not any(token.startswith('rd=') for token in tokens),
            'The stock cache control requires normal root boot')
    require(not any(token.partition('=')[0] == 'launchd_unsecure_cache' for token in tokens),
            'A cache policy is already present')
    if omit_keepsyms:
        require(tokens.count('keepsyms=1') == 1,
                'Expected the reviewed symbol-retention argument')
        tokens.remove('keepsyms=1')
    tokens.append('launchd_unsecure_cache=1')
    result = ' '.join(tokens)
    require(len(result.encode('ascii')) < 1024, 'Loader boot arguments exceed 1023 bytes')
    return result


def clear_free_clusters(path):
    # Use the same normalization as the retained K80 transient boot packs.
    # mcopy can leave the original kernel in clusters it marks free.
    before = path.read_bytes()
    bps, sectors_per_cluster, reserved, copies = struct.unpack_from('<HBHB', before, 11)
    sectors, fat_sectors, flags = struct.unpack_from('<IIH', before, 32)
    require(before[510:512] == b'\x55\xaa' and before[82:90] == b'FAT32   '
            and bps == 512 and copies == 2 and flags == 0 and reserved >= 7
            and sectors * bps == len(before) and fat_sectors > 0
            and 0 < sectors_per_cluster <= 128 and not sectors_per_cluster & (sectors_per_cluster - 1),
            'Unexpected FAT32 geometry')
    fat_start = reserved * bps
    fat_bytes = fat_sectors * bps
    data_start = fat_start + copies * fat_bytes
    fat = before[fat_start:fat_start + fat_bytes]
    require(data_start < len(before) and before[fat_start + fat_bytes:data_start] == fat,
            'FAT32 copies differ')
    cluster_bytes = sectors_per_cluster * bps
    count = (len(before) - data_start) // cluster_bytes
    require((count + 2) * 4 <= len(fat), 'FAT32 table is shorter than the data area')
    clean = bytearray(before)
    empty = bytes(cluster_bytes)
    cleared = 0
    for index in range(count):
        if struct.unpack_from('<I', fat, (index + 2) * 4)[0] & 0x0fffffff:
            continue
        offset = data_start + index * cluster_bytes
        if before[offset:offset + cluster_bytes] != empty:
            clean[offset:offset + cluster_bytes] = empty
            cleared += cluster_bytes
    path.write_bytes(clean)
    return cleared


def iris_probe_inputs(path, trial):
    result = BUILD['read_json'](path)
    full = result['full_link']
    require(result['passed'] and full['startup_connected'] and not full['firmware_started']
            and full['undefined_symbols'] == 0 and not result['phone_access']
            and not result['decoder_connected'], 'Expected an offline pre-firmware Iris board probe')
    recipe = BUILD['read_json'](pinned(full['recipe']))
    require(pinned(recipe['baseline_command']) == trial / 'link.command.json' and
            pinned(recipe['baseline_filelist']) == trial / 'link.filelist',
            'Iris kernel uses a different base trial')
    kernel = pinned(full['kernel'])
    require(recipe['arguments'][recipe['arguments'].index('-o') + 1] == str(kernel),
            'Video kernel differs from its link output')
    return kernel, pinned(result['native_adt']['artifact'])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--trial', type=Path, required=True)
    parser.add_argument('--baseline-review', type=Path, required=True)
    parser.add_argument('--guarded-package', type=Path, required=True)
    seed_options = parser.add_mutually_exclusive_group(required=True)
    seed_options.add_argument('--seed-evidence', type=Path)
    seed_options.add_argument('--persistent-mount', action='store_true',
                              help='package the linked iOS 26 persistent Data candidate offline')
    seed_options.add_argument('--isolated-migration', action='store_true',
                              help='package the isolated HFSX migration control offline')
    seed_options.add_argument('--ramfs-control', action='store_true',
                              help='boot the persistent-capable kernel with its original volatile ramfs Data mode')
    seed_options.add_argument('--baseline-control', action='store_true',
                              help='retain the baseline ADT and boot menu without a Data seed')
    parser.add_argument('--retain-boot-arg-control', action='store_true',
                        help='add only the retained Data boot flag to the baseline control')
    parser.add_argument('--compact-gzip', type=Path,
                        help='verify a second container with the same boot bytes compressed by libdeflate-gzip')
    parser.add_argument('--stock-trust-cache', type=Path,
                        help='include the pinned original 23G90 static trust cache')
    parser.add_argument('--extra-cdhash', action='append', default=[],
                        help='append a 40-hex-char SHA256 CDHash as an additional v2 trust module')
    parser.add_argument('--request-default-wallpaper', action='store_true',
                        help='allow the existing skipsetup helper to request default wallpaper')
    parser.add_argument('--stock-cache-hfs-init', type=Path,
                        help='verify the original 23G90 cache and signature with this persistent HFSX PID 1')
    parser.add_argument('--stock-launchd-cache-development', action='store_true',
                        help='opt-in stock launchd cache development mode for a signed normal-root trial')
    parser.add_argument('--omit-keepsyms', action='store_true',
                        help='omit kernel symbol retention to fit the cache trial within the 1023-byte command line')
    parser.add_argument('--shared-data-volume-control', action='store_true',
                        help='diagnostic upstream shared-volume argument; HFSX applicability remains unproven')
    parser.add_argument('--populated-migration-control', action='store_true',
                        help='package the volatile overlay on read-only populated Data')
    parser.add_argument('--iris-board-probe', type=Path,
                        help='package the pre-firmware Iris kernel and video ADT linked from this trial')
    parser.add_argument('--zorn-wifi-adt', action='store_true',
                        help='export /arm-io/wlan and /chosen/mac-address-wifi0 in the static ADT before launchd starts')
    parser.add_argument('--display-gamut', default=None,
                        help='override /product/artwork-display-gamut in the static ADT (e.g. sRGB)')
    parser.add_argument('--zorn-audio-adt', action='store_true',
                        help='export V53AP /product/audio (acoustic-id) in the static ADT for VirtualAudio routing')
    parser.add_argument('--mpss-system-data', action='store_true',
                        help='publish metered en1 via DHCP instead of the scoped IPv4 probe')
    parser.add_argument('--mpss-rmtfs-shadow', action='store_true')
    parser.add_argument('--mpss-rmtfs-readonly', action='store_true')
    parser.add_argument('--mpss-stop-seconds', type=int,
                        help='request a diagnostic stop 1..3600 seconds after experimental MPSS ready')
    parser.add_argument('--mpss-dma-fd', type=Path, help='K80 FD with reserved MPSS metadata slots')
    parser.add_argument('--zorn-mpss', choices=('probe', 'boot'),
                        help='observe modem resources or attempt experimental MPSS cold start (default off)')
    parser.add_argument('--ram-gib', type=int, choices=(8, 12), default=os.environ.get('UNIXNU_RAM_GIB', '8'),
                        help='XNU window ceiling, 12 requires an adaptive DarwinBoot26 loader or FD')
    parser.add_argument('--adaptive-fd', type=Path, help='optional rebuilt K80 FD for the 12 GiB ceiling')
    parser.add_argument('--adaptive-fd-sha256')
    parser.add_argument('--adaptive-loader', type=Path, help='rebuilt standalone DarwinBoot26.efi for the 12 GiB ceiling')
    parser.add_argument('--adaptive-loader-sha256')
    DATA['add_data_size'](parser)
    args = parser.parse_args()
    DATA['validate_size'](parser, args)
    if args.retain_boot_arg_control and not args.baseline_control:
        parser.error('--retain-boot-arg-control requires --baseline-control')
    if args.ram_gib == 12:
        if args.iris_board_probe:
            parser.error('The pre-firmware Iris probe requires its exact original ADT')
        has_fd = bool(args.adaptive_fd and args.adaptive_fd_sha256)
        has_loader = bool(args.adaptive_loader and args.adaptive_loader_sha256)
        if not args.persistent_mount or not (has_fd or has_loader):
            parser.error('12 GiB requires persistent Data and either --adaptive-loader/--adaptive-loader-sha256 or --adaptive-fd/--adaptive-fd-sha256')
    elif args.ram_gib != 8 or args.adaptive_fd or args.adaptive_fd_sha256 or args.adaptive_loader or args.adaptive_loader_sha256:
        parser.error('Use RAM 8 or 12 and specify adaptive firmware/loader only for 12')
    if args.data_size_gib != 4 and not args.persistent_mount:
        parser.error('Custom Data requires a persistent build')
    if args.request_default_wallpaper and not args.persistent_mount:
        parser.error('--request-default-wallpaper requires --persistent-mount')
    if args.omit_keepsyms and not args.stock_launchd_cache_development:
        parser.error('--omit-keepsyms requires --stock-launchd-cache-development')
    stock_trust = None
    trial = args.trial.resolve(strict=True)
    early_media = args.persistent_mount or args.isolated_migration or args.ramfs_control
    link = BUILD['read_json'](trial / ('offline.json' if early_media else 'link-receipt.json'))
    seed = None
    if early_media:
        seed = pinned(link['write_seed'])
        sys.path.insert(0, str(PROJECT / 'UniXNU/drivers/DarwinBoot/Test'))
        import packed_ramdisk
        layout, seed_header = packed_ramdisk.inspect(seed)
        DATA['validate_seed'](layout, args.data_size_gib, seed_header)
        require(link.get('data_size_gib', 4) == args.data_size_gib, 'Kernel Data size differs')
    extra_hashes = sorted(value.lower() for value in args.extra_cdhash)
    require(not extra_hashes or args.stock_trust_cache, 'Extra CDHashes require the pinned stock bundle')
    require(len(set(extra_hashes)) == len(extra_hashes) and
            all(re.fullmatch('[0-9a-f]{40}', value) for value in extra_hashes), 'Invalid or duplicate CDHash')
    native_trust = check_native_metal_trust(trial, link, extra_hashes)
    if args.stock_trust_cache:
        require(args.persistent_mount, 'The 23G90 stock trust control requires persistent Data')
        prep = PROJECT / 'UniXNU-zorn/scripts/prepare-zorn-trustcache.py'
        stock_trust = args.stock_trust_cache.resolve(strict=True)
        require(BUILD['file_pin'](stock_trust)['sha256'] == runpy.run_path(str(prep))['IOS26_BUNDLE'],
                'Expected the unchanged original 23G90 static trust cache bundle')
        if args.extra_cdhash:
            orig = stock_trust.read_bytes()
            orig_count = struct.unpack_from('<I', orig, 0)[0]
            orig_offsets = list(struct.unpack_from('<' + 'I' * orig_count, orig, 4))
            modules = []
            for idx, off in enumerate(orig_offsets):
                end = orig_offsets[idx + 1] if idx + 1 < orig_count else len(orig)
                modules.append(orig[off:end])
            extra_mod = (struct.pack('<I16sI', 2,
                uuid.uuid5(uuid.NAMESPACE_URL, 'zorn-extra-trust:' + ':'.join(extra_hashes)).bytes,
                len(extra_hashes)) + b''.join(bytes.fromhex(h) + bytes([2, 0, 0, 0]) for h in extra_hashes))
            modules.append(extra_mod)
            offset = 4 * (1 + len(modules))
            new_offsets = []
            for mod in modules:
                new_offsets.append(offset)
                offset += len(mod)
            ext_path = trial / 'extended-trustcache.bundle'
            ext_path.write_bytes(struct.pack('<' + 'I' * (1 + len(new_offsets)), len(new_offsets), *new_offsets) + b''.join(modules))
            stock_trust = ext_path
    verify_keystore_output(link.get('keystore_output'))
    migration = link.get('populated_migration_overlay')
    if link.get('native_staging_pair'):
        require(migration and args.populated_migration_control and link.get('native_stock_staging'),
                'The two-app staging control requires the volatile retained-Data backend')
    require(bool(migration) == args.populated_migration_control and
            (not migration or args.persistent_mount), 'Populated migration mode mismatch')
    if migration:
        replay = BUILD['read_json'](pinned(migration))
        records = pinned(dict(path=str(Path(migration['path']).with_name('migration-pages.bin')),
                              sha256=replay['packed_sha256']))
        require(pinned(link['kernel']).read_bytes().count(records.read_bytes()) == 1,
                'Embedded populated migration records differ from replay input')
    signed_native_root = bool(link.get('signed_native_root'))
    apfs_data = bool(link.get('retained_apfs'))
    if args.stock_cache_hfs_init:
        require(not apfs_data and not migration and not args.isolated_migration and not args.ramfs_control,
                'Stock HFSX startup requires native persistent Data')
    normal_cache = apfs_data or args.stock_cache_hfs_init is not None
    if normal_cache:
        require(args.persistent_mount and signed_native_root and stock_trust
                and (not args.stock_launchd_cache_development or not apfs_data),
                'Stock startup requires the signed normal root and stock cache validation')
    apfs_root_cache = hfs_root_cache = None
    signed_root_selector = link.get('signed_root_selector')
    if signed_root_selector:
        pinned(signed_root_selector)
    if signed_native_root:
        require(args.persistent_mount and link.get('verified_root_read_policy'),
                'Native root requires the exact signed HFS policy and persistent Data')
    if args.stock_launchd_cache_development:
        require(signed_native_root and args.persistent_mount and stock_trust,
                'Cache development mode requires signed normal-root boot and the original trust cache')
    cache_development = None
    watchdog_policy = link.get('stock_watchdog_policy')
    if watchdog_policy:
        require(args.stock_launchd_cache_development, 'The stock watchdog policy requires the explicit native-cache diagnostic')
        for member in watchdog_policy.values():
            pinned(member)
    persona_template = link.get('retired_empty_persona_template')
    if persona_template:
        require(args.stock_launchd_cache_development and signed_native_root,
                'The empty persona comparison requires the explicit signed native-cache diagnostic')
        for member in persona_template.values():
            pinned(member)
    session_directories = link.get('session_directories')
    if session_directories:
        require((args.stock_launchd_cache_development or normal_cache) and signed_native_root and not persona_template,
                'Session directories require normal signed native-cache Data')
        for member in session_directories.values():
            pinned(member)
    kernel = pinned(link['kernel'])
    iris_adt = None
    if args.iris_board_probe:
        require(args.persistent_mount and normal_cache and not migration,
                'Iris probe requires the normal persistent root trial')
        kernel, iris_adt = iris_probe_inputs(args.iris_board_probe.resolve(strict=True), trial)
    builtin_args = link.get('builtin_root_args')
    if builtin_args:
        require(signed_native_root and (args.stock_launchd_cache_development or normal_cache),
                'Built-in root arguments require a signed native-cache configuration')
    if args.shared_data_volume_control:
        require(builtin_args and args.persistent_mount and args.stock_launchd_cache_development
                and not persona_template and not args.omit_keepsyms,
                'Shared-volume control requires normal retained Data without template retirement')
    review = BUILD['read_json'](args.baseline_review)
    guarded = BUILD['read_json'](args.guarded_package)
    require(review['boot_tag'] == guarded['boot_tag'] == link['previous_boot_tag'], 'Baseline identities disagree')
    original = pinned(guarded['FAT'])
    root = review['root_image']
    require(root['sha256'] == guarded['root_sha256'], 'Installed root receipt differs')
    firmware = review['inputs']['retained_firmware_closure']
    pinned(firmware)
    embedded = link.get('embedded_seed')
    stock_app_view = link.get('stock_app_view')
    persistent_start_delay_ms = link.get('persistent_start_delay_ms', 0)
    persistent_start_gpu_ready_ms = link.get('persistent_start_gpu_ready_ms', 0)
    require(not (persistent_start_delay_ms or persistent_start_gpu_ready_ms) or args.persistent_mount,
            'The startup wait control requires persistent Data at runtime')
    if early_media:
        require(link['persistent_mount'] == (args.persistent_mount or args.ramfs_control)
                and link.get('isolated_migration', False) == args.isolated_migration
                and link['boot_tag'] != link['previous_boot_tag'],
                'A freshly linked candidate for the selected Data mode is required')
        root_overlay = BUILD['read_json'](pinned(link['root_overlay']))
        require(root_overlay['source_verified'] and root_overlay['intended_for_ram_overlay']
                and not root_overlay['root_installed']
                and root_overlay['donor']['sha256'] == guarded['root_sha256'],
                'Persistent PID 1 overlay differs from the installed root')
        composition = BUILD['read_json'](pinned(root_overlay['composition']))
        if apfs_data:
            apfs_root_cache = verify_apfs_root_cache(root_overlay)
        elif args.stock_cache_hfs_init:
            hfs_root_cache = verify_stock_root_cache(root_overlay, BUILD['file_pin'](args.stock_cache_hfs_init.resolve(strict=True)))
        if args.stock_launchd_cache_development:
            stock_cache = runpy.run_path(str(HERE.with_name('ios26-stock-app-view') /
                                             'restore-stock-launchd-cache.py'))
            cache_composition = composition
            cache_source = root_overlay['composition']
            if composition.get('profile') == (
                    'System/Library/Preferences/Logging/Subsystems/com.apple.usermanagerd.plist'):
                # A logging-only child root inherits the original signed cache.
                # Verify the exact parent and the child's read-back hashes;
                # merely pointing to a stock cache elsewhere is insufficient.
                cache_source = composition['source_composition']
                cache_composition = BUILD['read_json'](pinned(cache_source))
                require(composition.get('privacy_unchanged') is True
                        and composition.get('executable_changes') is False
                        and composition['candidate'] == root_overlay['candidate']
                        and composition['previous'] == cache_composition['candidate']
                        and cache_composition.get('passed') and cache_composition.get('filesystem_verified')
                        and not cache_composition.get('root_installed'),
                        'Native logging root must preserve the exact verified cache parent')
                for name, role in (('System/Library/xpc/launchd.plist', 'stock_cache'),
                                   ('System/Library/xpc/launchd.plist.sig', 'detached_signature')):
                    require(composition['protected_files'][name]['sha256'] ==
                            cache_composition[role]['sha256'],
                            'Native logging root changed the original cache or signature')
            if hfs_root_cache is not None:
                cache_development = dict(stock_cache=dict(sha256=hfs_root_cache['cache_sha256']),
                    detached_signature=dict(sha256=hfs_root_cache['signature_sha256']),
                    cache_source=cache_source, composition=root_overlay['composition'],
                    omit_keepsyms=args.omit_keepsyms, runtime_amfi_cache_validation=False,
                    signed_root_reads=True, purpose='Diagnostic normal-boot control; not native AMFI qualification')
            else:
                cache = pinned(cache_composition['stock_cache'])
                signature = pinned(cache_composition['detached_signature'])
                require(composition.get('passed') and composition.get('filesystem_verified')
                        and not composition.get('root_installed')
                        and cache_composition['stock_cache']['sha256'] == stock_cache['CACHE_SHA256']
                        and cache_composition['detached_signature']['sha256'] == stock_cache['SIGNATURE_SHA256'],
                        'Cache control requires the verified original 23G90 cache and signature')
                stock_cache['verify_signature'](cache, signature)
                cache_development = dict(stock_cache=cache_composition['stock_cache'],
                    detached_signature=cache_composition['detached_signature'], cache_source=cache_source,
                    composition=root_overlay['composition'], omit_keepsyms=args.omit_keepsyms,
                    runtime_amfi_cache_validation=False, signed_root_reads=True,
                    purpose='Diagnostic normal-boot control; not native AMFI qualification')
        require(composition.get('isolated_migration', False) == args.isolated_migration,
                'Root composition does not match the selected Data mode')
        if link.get('native_stock_staging'):
            pinned(link['native_stock_staging'])
        if composition.get('migration_stderr'):
            require(migration and link.get('migration_text_serial'),
                    'Native migration stderr requires volatile Data and its bounded serial receiver')
        if composition.get('coordinator_log'):
            require(migration and link.get('coordinator_serial') and composition.get('populated_observer'),
                    'Coordinator stderr requires a matched serial receiver and volatile Data')
            pinned(composition['coordinator_log']['replacement'])
        if link.get('populated_registration_sampler') or composition.get('populated_observer'):
            require(migration and link.get('populated_registration_sampler') and composition.get('populated_observer'),
                    'Populated registration sampler requires a matching root and RAM-only Data overlay')
            for role in ('program', 'job', 'wire', 'implementation'):
                pinned(composition['observer'][role])
        if args.ramfs_control:
            require(not stock_app_view and composition.get('metadata_only') is True,
                    'The ramfs comparison requires the matching plain-App ownership control')
        if stock_app_view:
            view = BUILD['read_json'](pinned(stock_app_view))
            require(composition.get('stock_app_view') is True
                    and bool(composition.get('isolated_pid1')) == args.isolated_migration
                    and view.get('persistent_mount', False) == args.persistent_mount
                    and view.get('stock_app_mount_style', 'union') == composition.get('stock_app_mount_style', 'union')
                    and view['kernel'] == link['kernel'],
                    'The stock app view requires its exact linked kernel, root and Data mode')
        elif args.isolated_migration:
            require(composition.get('observer'), 'Isolated migration requires a signed serial observer')
            for role in ('program', 'job', 'wire'):
                pinned(composition['observer'][role])
        require(kernel.read_bytes().count(seed.read_bytes()) == 1, 'Kernel must embed the exact Data seed')
        embedded = link['write_seed']
    elif args.baseline_control:
        require(link.get('handoff_only') and not embedded, 'Control requires baseline kernel composition')
    else:
        seed = pinned(BUILD['read_json'](args.seed_evidence)['data_seed'])
        if embedded:
            require(pinned(embedded) == seed and kernel.read_bytes().count(seed.read_bytes()) == 1,
                    'Embedded seed differs from the reviewed input')
        sys.path.insert(0, str(PROJECT / 'UniXNU/drivers/DarwinBoot/Test'))
        import packed_ramdisk
        layout, _ = packed_ramdisk.inspect(seed)
        require(layout['packed'] and layout['bytes'] == 8 << 30, 'Expected the pinned packed 8 GiB seed')
    loader_seed = seed is not None and not embedded
    baseline_members = guarded['verified_members']
    for member, digest in baseline_members.items():
        require(hashlib.sha256(extract(original, member)).hexdigest() == digest, f'Baseline member changed: {member}')
    payload_tool = UEFI / 'scripts/make-zorn-payload.py'
    adt = trial / 'kernel.macho.adt'
    base_adt = extract(original, ADT)
    update_adt = runpy.run_path(str(payload_tool))['trustcache_adt']
    new_adt = (update_adt(base_adt, omit_ramdisk=not loader_seed, with_trust_cache=bool(stock_trust),
                         packed_data=bool(loader_seed), persistent_data=True,
                         with_wlan=bool(args.zorn_wifi_adt), display_gamut=args.display_gamut,
                         with_audio=bool(args.zorn_audio_adt))
               if loader_seed or stock_trust or args.zorn_wifi_adt or args.display_gamut or args.zorn_audio_adt else base_adt)
    expected_adt = (update_adt(base_adt, omit_ramdisk=True, with_trust_cache=True,
                               with_wlan=bool(args.zorn_wifi_adt), display_gamut=args.display_gamut,
                               with_audio=bool(args.zorn_audio_adt))
                    if stock_trust or args.zorn_wifi_adt or args.display_gamut or args.zorn_audio_adt else base_adt)
    require(update_adt(new_adt, omit_ramdisk=True, with_trust_cache=bool(stock_trust),
                       with_wlan=bool(args.zorn_wifi_adt), display_gamut=args.display_gamut,
                       with_audio=bool(args.zorn_audio_adt)) == expected_adt,
            'ADT changed beyond the packed Data and stock TrustCache handoffs')
    uuid_receipt = link.get('k80_platform_uuid')
    if uuid_receipt:
        require(args.isolated_migration and new_adt == base_adt, 'Late UUID requires the unchanged isolated ADT')
        pinned(uuid_receipt['source'])
        pinned(uuid_receipt['input'])
    if iris_adt:
        video = runpy.run_path(str(BUILD['REPO'] / 'scripts/iris_native_adt.py'))
        spec, dt, codec = video['load_sources']()
        require(new_adt == pinned(spec['base_adt']).read_bytes(), 'Video ADT uses a different root handoff')
        projected, _ = video['project'](spec, dt, codec, new_adt, pinned(spec['recovery_fdt']).read_bytes())
        require(projected == iris_adt.read_bytes(), 'Packaged video ADT differs from K80 source projection')
        new_adt = projected
    if args.ram_gib == 12:
        new_adt = update_adt(new_adt, owned_memory=12 << 30, omit_ramdisk=True,
                             with_trust_cache=bool(stock_trust))
    if args.persistent_mount:
        window = b'darwinboot-memory-size'.ljust(32, b'\0')
        require(new_adt.count(window) == 1 and window + struct.pack('<IQ', 8, args.ram_gib << 30) in new_adt,
                'Unexpected XNU memory window in persistent ADT')
    adt.write_bytes(new_adt)
    menu = trial / 'unixnu.toml'
    before = extract(original, MENU).decode()
    old_entry, = tomllib.loads(before)['entry']
    old_args = old_entry['args']
    require(old_entry['type'] == 'xnu' and 'initrd' not in old_entry and before.count(old_args) == 1,
            'Expected the reviewed UFS-only XNU menu')
    require({'rd=md0', 'zorn26_trial_seconds=300', 'zorn26_prearmed_recovery=1', 'zorn_wdt=1'} <= set(old_args.split()),
            'Root selection or watchdog changed')
    add_retained_flag = not args.baseline_control or args.retain_boot_arg_control
    new_args = old_args
    if signed_native_root:
        require(old_args.split().count('rd=md0') == 1 and
                not any(arg.startswith('rootdev=') for arg in old_args.split()),
                'Unexpected root selector in the reviewed menu')
        new_args = ' '.join('rootdev=md0' if arg == 'rd=md0' else arg for arg in old_args.split())
    if args.persistent_mount:
        new_args = ' '.join(arg for arg in new_args.split() if arg != 'zorn26_retained_data_ro=1')
        new_args += ' zorn26_data_write=1'
    elif args.ramfs_control:
        require(not {arg.partition('=')[0] for arg in old_args.split()} & {
            'zorn26_data_write', 'zorn26_retained_data_ro', 'zorn26_migration_ram_data'},
            'The ramfs control must leave the persistent Data modes disabled')
    elif args.isolated_migration:
        require(not any(arg.partition('=')[0] in (
            'zorn26_data_write', 'zorn26_retained_data_ro', 'zorn26_migration_ram_data')
            for arg in old_args.split()), 'Isolated migration requires a clean Data boot policy')
        require(b'ephemeral-storage'.ljust(32, b'\0') not in new_adt,
                'Isolated migration ADT must allow first-boot migration')
        new_args += ' zorn26_migration_ram_data=1'
    elif add_retained_flag:
        new_args += ' zorn26_retained_data_ro=1'
    if args.request_default_wallpaper:
        wallpaper_args = [arg for arg in new_args.split() if arg.partition('=')[0] == 'sb_wallpaper']
        require(wallpaper_args == ['sb_wallpaper=0'] and ' sb_wallpaper=0' in new_args,
                'Expected one disabled wallpaper request in the reviewed menu')
        new_args = new_args.replace(' sb_wallpaper=0', '', 1)
    if builtin_args:
        new_args = BOOT_ARGUMENTS['compact'](new_args)
    if args.stock_launchd_cache_development:
        new_args = stock_cache_development_args(new_args, args.omit_keepsyms)
    require(not any(token.partition('=')[0] in ('zorn_mpss_probe', 'zorn_mpss_boot', 'zm32', 'zmstop', 'zmro', 'zmsys')
                    for token in new_args.split()), 'Unexpected MPSS option in baseline menu')
    if args.zorn_mpss:
        require(args.zorn_audio_adt and not args.baseline_control,
                'MPSS requires the K80 audio transport and a candidate kernel')
        objects = {Path(line).name for line in pinned(link['filelist']).read_text().splitlines()}
        require({'zorn_audio_ZornAudioProbe26.cpo', 'zorn_audio_ZornAdspTransport.cpo',
                 'zorn_audio_ZornModemFirmware.cpo'} <= objects, 'Missing MPSS transport objects')
        new_args += f' zorn_mpss_{args.zorn_mpss}=1'
    if args.mpss_stop_seconds is not None:
        require(args.zorn_mpss == 'boot' and 1 <= args.mpss_stop_seconds <= 3600,
                'MPSS stop requires experimental boot and 1..3600 seconds')
        new_args += f' zmstop={args.mpss_stop_seconds}'
    if args.mpss_rmtfs_readonly:
        require(args.mpss_dma_fd and 30 <= (args.mpss_stop_seconds or 0) <= 180 and args.zorn_mpss == 'boot',
                'Read-only RMTFS requires the reserved FD and a 30..180 second boot')
        new_args += ' zmro=2' if args.mpss_rmtfs_shadow else ' zmro=1'
    if args.mpss_system_data:
        require(args.zorn_mpss == 'boot' and args.mpss_rmtfs_shadow,
                'System data requires the bounded MPSS RAM shadow session')
        ipa = {f'zorn_audio_ArmSmmu4K{part}.o' for part in ('', 'Context', 'Program', 'Live', 'Streams')}
        require(ipa | {'zorn_audio_ZornMpssGlink.o'} <= objects,
                'System data needs IPA and MPSS GLINK. Build with ZORN_MPSS_GLINK_SOURCE set')
        new_args += ' zmsys=1'
    if args.mpss_rmtfs_shadow:
        require(args.mpss_rmtfs_readonly, 'RAM shadow requires read-only RMTFS backing')
    if args.mpss_dma_fd:
        require(args.zorn_mpss and args.ram_gib == 8, 'MPSS DMA requires an 8 GiB MPSS candidate')
        new_args += ' zm32=1'
    shared_data = None
    if args.shared_data_volume_control:
        shared_data = SHARED_DATA['record'](new_args)
        new_args = shared_data['after']
        cache_development['omit_keepsyms'] = True
    SHARED_DATA['validate'](shared_data, new_args)
    if builtin_args:
        BOOT_ARGUMENTS['validate'](builtin_args, kernel.read_bytes(), new_args)
        require(len(new_args.encode('ascii')) <= 1000, 'Compact menu exceeds the official 1000-byte guidance')
    if normal_cache and not args.stock_launchd_cache_development:
        require(all(arg.partition('=')[0] != 'launchd_unsecure_cache' for arg in new_args.split()),
                'Stock startup requires normal launchd cache validation')
    require(len(new_args.encode('ascii')) < 1024, 'Loader boot arguments exceed 1023 bytes')
    menu_text = before.replace(old_args, new_args)
    expected_menu = tomllib.loads(before)
    expected_menu['entry'][0]['args'] = new_args
    if loader_seed:
        menu_text += f'\ninitrd = "{INITRD}"\n'
        expected_menu['entry'][0]['initrd'] = INITRD
    menu.write_text(menu_text)
    require(tomllib.loads(menu.read_text()) == expected_menu, 'Unexpected menu edits')

    fat = trial / 'payload.img'
    require(not fat.exists(), 'Output payload already exists')
    shutil.copyfile(original, fat)
    new_members = {KERNEL: kernel}
    if not args.baseline_control:
        new_members.update({ADT: adt, MENU: menu})
    elif args.retain_boot_arg_control:
        new_members[MENU] = menu
    if loader_seed:
        new_members[PREFIX + '/' + INITRD] = seed
    if stock_trust:
        new_members[KERNEL + '.trustcache'] = stock_trust
    if args.ram_gib == 12 and args.adaptive_loader:
        adaptive_loader = pinned(dict(path=args.adaptive_loader, sha256=args.adaptive_loader_sha256))
        require(args.adaptive_loader_sha256 != baseline_members['EFI/UniXNU/Drivers/DarwinBoot26.efi'],
                'Expected a rebuilt adaptive DarwinBoot26.efi')
        new_members['EFI/UniXNU/Drivers/DarwinBoot26.efi'] = adaptive_loader
    for member, source in new_members.items():
        subprocess.run(['mcopy', '-o', '-i', fat, source, '::/' + member], check=True)
    before_normalization = BUILD['file_pin'](fat)['sha256']
    cleared = clear_free_clusters(fat)
    members = dict(baseline_members)
    members.update({member: BUILD['file_pin'](path)['sha256'] for member, path in new_members.items()})
    for member, digest in members.items():
        require(hashlib.sha256(extract(fat, member)).hexdigest() == digest, f'FAT readback differs: {member}')

    packer = UEFI / 'scripts/package-zorn-boot.py'
    require(str(packer) in guarded['pack_command'], 'Packer differs from the reviewed invocation')
    fd = pinned(guarded['FD'])
    if args.mpss_dma_fd:
        fd = pinned(dict(path=args.mpss_dma_fd,
                         sha256='60bb96a0d694d3b103678533b80edb9e86d55d48c7d374ad31663ef7d5c3436d'
                         if args.mpss_rmtfs_readonly else '59b9a5d66e006bd7f853492e8d6490e00afc8aff6602c62cf4a7f91efb82d782'))
    if args.ram_gib == 12 and args.adaptive_fd:
        adaptive = pinned(dict(path=args.adaptive_fd, sha256=args.adaptive_fd_sha256))
        require(args.adaptive_fd_sha256 != guarded['FD']['sha256'], 'Expected a rebuilt adaptive FD')
        fd = adaptive
    shim = pinned(guarded['BootShim'])
    boot = trial / 'boot.img'
    standard = trial / 'boot-standard.img' if args.compact_gzip else boot
    pack = [sys.executable, '-B', str(packer), '--pre-dxe-watchdog', '--ramdisk', str(fat),
            '--fd', str(fd), '-o', str(standard)]
    subprocess.run(pack, check=True)
    blob = standard.read_bytes()
    length, ramdisk = struct.unpack_from('<II', blob, 8)
    require(blob[:8] == b'ANDROID!' and ramdisk == 0 and struct.unpack_from('<I', blob, 40)[0] == 4,
            'Unexpected Android boot header')
    raw = gzip.decompress(blob[4096:4096 + length])
    prefix = shim.read_bytes() + fd.read_bytes()
    require(raw.startswith(prefix) and hashlib.sha256(memoryview(raw)[len(prefix):]).hexdigest()
            == BUILD['file_pin'](fat)['sha256'], 'Boot decompression readback differs')
    compact = None
    if args.compact_gzip:
        compressor = args.compact_gzip.resolve(strict=True)
        command = [str(compressor), '-12', '-c']
        compressed = subprocess.run(command, input=raw, stdout=subprocess.PIPE, check=True).stdout
        require(gzip.decompress(compressed) == raw, 'Compact gzip changed the boot bytes')
        pack_android = runpy.run_path(str(packer))['pack']
        rebuilt = pack_android(compressed, b'')
        require(len(rebuilt) < len(blob), 'Compact container is not smaller')
        new_length, new_ramdisk = struct.unpack_from('<II', rebuilt, 8)
        require(new_length == len(compressed) and new_ramdisk == 0
                and rebuilt[4096:4096 + new_length] == compressed
                and rebuilt[:8] == blob[:8] and rebuilt[16:4096] == blob[16:4096],
                'Compact container changed an unrelated Android header field')
        boot.write_bytes(rebuilt)
        compact = dict(compressor=BUILD['file_pin'](compressor), command=command,
                       standard=BUILD['file_pin'](standard),
                       decompressed_sha256=hashlib.sha256(raw).hexdigest())

    pin = BUILD['file_pin']
    expected_cdc = [] if early_media else ['ds573=00000000/00000000/00000000/7e5122ae']
    handoff_only = link.get('handoff_only', False)
    deferred = early_media or link.get('deferred_personalities', False)
    if iris_adt:
        expected_cdc.append('K80 IRIS26 <boot-tag> <wire-slot> <stage> pending | returned <status-hex> <source>')
    if not handoff_only:
        expected_cdc.append('rb574=1/<read counters>')
    if args.ramfs_control:
        expected_cdc.append('rbc=0')
    elif deferred:
        expected_cdc.append('rbc=2')
        if apfs_data:
            expected_cdc.append('rbc=5 on APFS driver load failure, before writable media publication')
    if stock_app_view:
        expected_cdc.extend(('sv=0', 'svi=0'))
    elif args.isolated_migration:
        expected_cdc.append('ma=<migration sample>')
    if link.get('stock_migration_fileops'):
        expected_cdc.append('K80 MIG <transfer> <file operations> <paths>' if migration else
                            'mf=<stock migration file operations>')
    if link.get('stock_migration_vfs_trace'):
        expected_cdc.append('mfe=<stock migration VFS errors>')
    if link.get('stock_app_signature_trace'):
        pinned(link['stock_app_signature_trace'])
        expected_cdc.append('sasc=<lsd signature results for Calculator, Weather and Settings>')
        expected_cdc.append('K80 SASC <transfer> <lsd signature results>')
    if link.get('stock_app_open_trace'):
        pinned(link['stock_app_open_trace'])
        expected_cdc.append('saopen=<stock App opens>')
        if link.get('stock_app_open_cadence'):
            expected_cdc.append('K80 SAOPEN <transfer> <stock App opens>')
        if link.get('stock_static_trust_count'):
            expected_cdc.append('satc=<loaded static trust count>')
    if link.get('session_read'):
        for item in link['session_read'].values():
            pinned(item)
        expected_cdc.append('K80 PREF26 <transfer> <open/read/full/digest match/copy error by stock actor>')
    if link.get('stock_persona_trace'):
        pinned(link['stock_persona_trace'])
        expected_cdc.append('K80 SAPER <transfer> <usermanagerd persona outcomes>')
        if link.get('stock_persona_progress'):
            expected_cdc.append('saper=<usermanagerd persona outcomes>')
    if link.get('stock_keystore_trace'):
        pinned(link['stock_keystore_trace'])
        expected_cdc.extend(('aksobs=<native keybag service state>',
                             'K80 SAKS <transfer> <native keybag service state>'))
    if link.get('stock_persona_bootstrap_trace'):
        pinned(link['stock_persona_bootstrap_trace'])
        expected_cdc.append('K80 SABOOT <transfer> <wait status with presence bit> <allocated types> <path types>')
    if link.get('k80_qtb_provider'):
        pinned(link['k80_qtb_provider'])
    for item in (link.get('native_boot_output_trace', []) + link.get('native_fs_control_trace', [])
                 + link.get('startup_dim10', [])):
        pinned(item)
    if link.get('native_boot_output_trace'):
        expected_cdc.append('K80 NBOOT26 / NOUT26 / NDATA26 / NEND26: one bounded original stdout/stderr packet')
    if link.get('native_fs_control_trace'):
        require(not link.get('native_boot_output_trace'), 'Native observers share two reserved CDC slots')
        expected_cdc.append('K80 FSC26 / FCMETA26 / FCALL26 / FCEND26: two frozen original fsctl result fragments')
    if link.get('startup_dim10'):
        expected_cdc.append('K80 DIM10: original boot DBV, one lower target and fresh panel readback; not calibrated nits')
    if link.get('migration_catalog'):
        require(migration and link.get('stock_migration_fileops'), 'Migration catalog lacks its read-only backing or file listener')
        for member in link['migration_catalog']:
            pinned(member)
        expected_cdc.append('K80 MCAT26 <transfer> <services> <all manifest and executable open masks> '
                            '<migration-process open masks> <private 4 KiB pages> <I/O errors> <capacity errors>')
    if link.get('session_mount_list'):
        require(link.get('migration_catalog') and link.get('stock_session_statfs_trace'),
                'The session mount list requires both compiled observations')
        for member in link['session_mount_list']:
            pinned(member)
        expected_cdc.append('K80 SMNT26 <transfer> <usermanagerd mount-list and empty-path observation bits>')
    if link.get('native_staging_terminal_packet'):
        require(link.get('native_stock_staging'), 'Native staging counters require the linked staging backend')
        expected_cdc.append('nstg=<stage/files/MiB/failures/errno> in early progress')
        expected_cdc.append('K80 NSTG26 <transfer> <stage/files/MiB/failures/errno> once at terminal staging')
    if link.get('stock_session_statfs_trace'):
        pinned(link['stock_session_statfs_trace'])
        expected_cdc.append('sfs26{0..3}=<first bounded filesystem observation in each group>')
        expected_cdc.append('K80 SFS26 <transfer> <slot> <operation stage errno path type mount flags, or empty>')
    verified_root_read_table = link.get('verified_root_read_table')
    verified_root_read_policy = link.get('verified_root_read_policy')
    if verified_root_read_table:
        table = pinned(verified_root_read_table).read_bytes()
        require(kernel.read_bytes().count(table) == 1, 'Embedded root read hash table differs')
    if verified_root_read_policy:
        policy = BUILD['read_json'](pinned(verified_root_read_policy))
        binary = kernel.read_bytes()
        for member in ('manifest', 'anchor'):
            require(binary.count(pinned(policy[member]).read_bytes()) == 1,
                    f'Embedded root read policy {member} differs')
    if persistent_start_delay_ms:
        expected_cdc.append(f'rdelay={persistent_start_delay_ms}')
    if persistent_start_gpu_ready_ms:
        expected_cdc.append('rgate=1')
    if args.zorn_mpss:
        expected_cdc.append('K80 MPSS preflight' if args.zorn_mpss == 'probe' else 'K80 MPSS boot step=')
    if args.mpss_system_data:
        expected_cdc.append('K80 MPSS data owner=en1')
    BUILD['write_json'](trial / 'package-review.json', dict(
        mpss_rmtfs_readonly=args.mpss_rmtfs_readonly,
        mpss_system_data=args.mpss_system_data,
        mpss_rmtfs_shadow=args.mpss_rmtfs_shadow,
        mpss_mode=args.zorn_mpss or 'off', mpss_stop_seconds=args.mpss_stop_seconds,
        swipe_surface_audit=link.get('swipe_surface_audit', False),
        scoped_imports=link.get('scoped_imports', False),
        boot_tag=link['boot_tag'], baseline_boot_tag=link['previous_boot_tag'],
        boot=pin(boot), kernel=pin(kernel), data_seed=pin(seed) if seed else None, ADT=pin(adt), menu=pin(menu),
        ram_ceiling_gib=args.ram_gib, data_size_gib=args.data_size_gib if early_media else None,
        FD=pin(fd), BootShim=pin(shim), FAT=pin(fat), verified_members=members,
        FAT_before_free_cluster_clear_sha256=before_normalization, FAT_cleared_free_bytes=cleared,
        firmware=firmware, root_image=root, pack_command=pack, packer=pin(packer), adt_tool=pin(payload_tool),
        trial_seconds=300, timeout_seconds=600, retries=0, data_read_only=not args.persistent_mount,
        native_stock_staging=link.get("native_stock_staging"),
        retained_apfs=link.get('retained_apfs'),
        apfs_root_cache=apfs_root_cache,
        hfs_root_cache=hfs_root_cache,
        native_staging_pair=bool(link.get('native_staging_pair')),
        migration_catalog=link.get('migration_catalog', []),
        session_mount_list=link.get('session_mount_list', []),
        keystore_output=link.get('keystore_output'),
        persistent_mount=args.persistent_mount, isolated_migration=args.isolated_migration,
        populated_registration_sampler=bool(link.get('populated_registration_sampler')),
        populated_migration_overlay=migration, backing_data_read_only=bool(migration) or not args.persistent_mount,
        ramfs_control=args.ramfs_control,
        request_default_wallpaper=args.request_default_wallpaper,
        stock_launchd_cache_development=cache_development,
        stock_watchdog_policy=watchdog_policy,
        retired_empty_persona_template=persona_template,
        session_directories=session_directories,
        builtin_root_args=builtin_args,
        shared_data_volume_control=shared_data,
        persistent_start_delay_ms=persistent_start_delay_ms,
        persistent_start_gpu_ready_ms=persistent_start_gpu_ready_ms,
        stock_app_view=stock_app_view,
        stock_migration_fileops=bool(link.get('stock_migration_fileops')),
        stock_migration_vfs_trace=bool(link.get('stock_migration_vfs_trace')),
        stock_app_open_trace=link.get('stock_app_open_trace'),
        session_read=link.get('session_read'),
        stock_app_signature_trace=link.get('stock_app_signature_trace'),
        stock_persona_trace=link.get('stock_persona_trace'),
        stock_keystore_trace=link.get('stock_keystore_trace'),
        stock_persona_bootstrap_trace=link.get('stock_persona_bootstrap_trace'),
        native_boot_output_trace=link.get('native_boot_output_trace', []),
        native_fs_control_trace=link.get('native_fs_control_trace', []),
        startup_dim10=link.get('startup_dim10', []),
        k80_qtb_provider=link.get('k80_qtb_provider'),
        k80_platform_uuid=uuid_receipt,
        stock_session_statfs_trace=link.get('stock_session_statfs_trace'),
        verified_root_read_table=verified_root_read_table,
        verified_root_read_policy=verified_root_read_policy,
        signed_native_root=signed_native_root,
        signed_root_selector=signed_root_selector,
        stock_trust_cache=pin(stock_trust) if stock_trust else None,
        native_metal_trust=native_trust,
        root_read_only=True,
        root_overlay=link.get('root_overlay'),
        persistent_data_formatted=False,
        layout_change=False, flash=False, device_ready=False, device_runs=0,
        handoff_only=handoff_only, embedded_seed=bool(embedded), baseline_control=args.baseline_control,
        retain_boot_arg_control=args.retain_boot_arg_control, compact_gzip=compact, deferred_personalities=deferred,
        **({'iris_board_probe': pin(args.iris_board_probe.resolve())} if iris_adt else {}),
        expected_cdc=expected_cdc))
    print(trial / 'package-review.json')


if __name__ == '__main__':
    main()
