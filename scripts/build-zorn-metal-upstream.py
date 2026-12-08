#!/usr/bin/env python3
"""Build upstream UniXNU/drivers/AdrenoMetal + metal2vulkan for K80 (arm64e-apple-ios26.0, ABI v1)."""
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import sys

WORKSPACE = Path(os.environ.get('UNIXNU_WORKSPACE', Path(__file__).resolve().parents[2]))
REPO = Path(__file__).resolve().parents[1]
UPSTREAM = Path(os.environ.get('UNIXNU_UPSTREAM', WORKSPACE / 'UniXNU'))
ADRENO_METAL = UPSTREAM / 'drivers/AdrenoMetal'
TOOL_ROOT = WORKSPACE / 'out/zorn/ios26-feasibility-20261107/toolchains'
RUST_BIN = TOOL_ROOT / 'rust-nightly-20261103/bin'
TARGET_JSON = WORKSPACE / 'out/zorn/ios26-feasibility-20261107/reference/houji/graphics/ios26/arm64e-apple-ios-pauth.json'
K80_METAL_DIR = WORKSPACE / 'out/zorn/ios26-feasibility-20261107/source/os/ios26/metal'
K80_METAL_PLUGIN_SRC = REPO / 'native/ios26/metal/NativeAdrenoMetalPlugin.mm'
K80_METAL_ABI = WORKSPACE / 'out/zorn/ios26-feasibility-20261107/source/common/gpu/metal-abi'
VULKAN_INC = WORKSPACE / 'out/zorn/ios26-feasibility-20261107/source/graphics/turnip/include'
TURNIP_DYLIB = WORKSPACE / 'out/zorn/turnip-upstream/libvulkan_freedreno.dylib'
OUT = WORKSPACE / 'out/zorn/adreno-metal-upstream'

PATCHES = [
    ADRENO_METAL / 'bridge/patches' / name
    for name in [
        '0001-runtime-phase1-observation.patch',
        '0002-runtime-obs5-correlation-and-fusion.patch',
        '0003-runtime-opt-b1-dynamic-feedback-loop.patch',
        '0004-runtime-obs3-manifest-and-inv-im.patch',
        '0005-runtime-opt-fe-state-dedup.patch',
        '0006-runtime-opt-pf-pass-fusion.patch',
        '0007-runtime-opt-fb-inpass.patch',
        '0008-runtime-m4-6-safety-cpuprof-ic3.patch',
        '0009-runtime-m4-7-cpu-ic3-dontcare.patch',
        '0010-runtime-m4-8-impw-seed-skip-and-over-gpu-gen.patch',
        '0011-runtime-m4-8-obs3-fast-reject.patch',
        '0012-runtime-m6-wired-memory-reclaim.patch',
        '0013-runtime-m49-over-seed-audit-fixes.patch',
        '0014-runtime-m65-compact-descriptor-pool-and-slabs.patch',
        '0096-consumer-worker-start.patch',
    ]
]
K80_METAL_PATCHES = [
    REPO / 'patches/gpu/ios26-upstream-metal/0001-k80-shared-memory-wc-fallback.patch',
    REPO / 'patches/gpu/ios26-upstream-metal/0002-k80-unaligned-buffer-copy-staging.patch',
]
ALL_PATCHES = PATCHES + K80_METAL_PATCHES


def sha256_file(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def find_llvm_tool(name: str) -> str:
    for candidate in (f'/opt/homebrew/opt/llvm/bin/{name}', shutil.which(name) or ''):
        if candidate and Path(candidate).is_file():
            return candidate
    raise FileNotFoundError(f'Missing required LLVM tool: {name}')


def ensure_metal2vulkan(pin: str) -> Path:
    src = OUT / 'metal2vulkan'
    if not (src / '.git').is_dir():
        print(f'Shallow-cloning metal2vulkan ({pin[:12]}) into {src}...')
        src.mkdir(parents=True, exist_ok=True)
        subprocess.run(['git', 'init', str(src)], check=True)
        subprocess.run(
            ['git', '-C', str(src), 'remote', 'add', 'origin', 'https://github.com/UniXNU/metal2vulkan.git'],
            check=True,
        )
        subprocess.run(
            ['git', '-C', str(src), 'fetch', '--depth', '1', '--filter=blob:none', 'origin', pin],
            check=True,
        )
        subprocess.run(['git', '-C', str(src), 'checkout', '--force', pin], check=True)
    patch_hash = hashlib.sha256()
    for patch in ALL_PATCHES:
        patch_hash.update(patch.name.encode())
        patch_hash.update(patch.read_bytes())
    stamp_text = f'{pin}\n{patch_hash.hexdigest()}\n'
    stamp_file = OUT / '.metal2vulkan-patched'
    head = subprocess.check_output(['git', '-C', str(src), 'rev-parse', 'HEAD'], text=True).strip()
    if head != pin:
        print(f'Fetching pinned metal2vulkan commit {pin}...')
        subprocess.run(
            ['git', '-C', str(src), 'fetch', '--depth', '1', '--filter=blob:none', 'origin', pin],
            check=True,
        )
        subprocess.run(['git', '-C', str(src), 'checkout', '--force', pin], check=True)
    if not (stamp_file.is_file() and stamp_file.read_text() == stamp_text and head == pin):
        subprocess.run(['git', '-C', str(src), 'reset', '--hard', pin], check=True)
        subprocess.run(['git', '-C', str(src), 'clean', '-fdx'], check=True)
        print(f'Applying {len(PATCHES)} upstream + {len(K80_METAL_PATCHES)} K80 AdrenoMetal patches to metal2vulkan...')
        for patch in ALL_PATCHES:
            subprocess.run(['git', '-C', str(src), 'apply', str(patch)], check=True)
        stamp_file.write_text(stamp_text)
    subprocess.run(
        [sys.executable, str(UPSTREAM / 'scripts/check-metal-runtime-interface.py'), '--source', str(src)],
        check=True,
    )
    return src


def compute_metal_build_id() -> str:
    h = hashlib.sha256()
    for path in sorted(ADRENO_METAL.rglob('*')):
        rel = path.relative_to(ADRENO_METAL)
        if path.is_file() and '.git' not in path.parts and rel.parts[0] != 'tools' and path.suffix in (
            '.h', '.mm', '.cpp', '.rs', '.patch'
        ):
            h.update(str(rel).encode())
            h.update(path.read_bytes())
    return h.hexdigest()


def main():
    if not TURNIP_DYLIB.is_file():
        raise FileNotFoundError(f'Missing Turnip dylib; run build-zorn-turnip-upstream.py first: {TURNIP_DYLIB}')
    inputs = json.loads((UPSTREAM / 'scripts/data/gpu-metal-vulkan-inputs.json').read_text())
    pin = inputs['translator']['commit']
    metal_commit = subprocess.check_output(['git', '-C', str(ADRENO_METAL), 'rev-parse', 'HEAD'], text=True).strip()

    OUT.mkdir(parents=True, exist_ok=True)
    m2v = ensure_metal2vulkan(pin)

    llvm_as = find_llvm_tool('llvm-as')
    llvm_readobj = find_llvm_tool('llvm-readobj')
    llvm_nm = find_llvm_tool('llvm-nm')

    rust_dir = OUT / 'rust-build'
    (rust_dir / '.cargo').mkdir(parents=True, exist_ok=True)
    (rust_dir / 'cargo-home').mkdir(parents=True, exist_ok=True)

    air_dir = OUT / 'air'
    air_dir.mkdir(parents=True, exist_ok=True)
    air_specs = {
        'NMB_FIXTURE_AIR': (
            m2v / 'crates/metal2vulkan-validation/fixtures/public/examples/runtime_examples.ll',
            air_dir / 'runtime_examples.air',
        ),
        'NMB_FC_AIR': (
            m2v / 'crates/metal2vulkan-validation/fixtures/public/kernel_function_constant_gate_fold.ll',
            air_dir / 'function_constant.air',
        ),
        'NMB_SCANOUT_AIR': (
            ADRENO_METAL / 'shaders/scanout_convert.ll',
            air_dir / 'scanout_convert.air',
        ),
        'NMB_YCBCR_AIR': (
            ADRENO_METAL / 'shaders/ycbcr_convert.ll',
            air_dir / 'ycbcr_convert.air',
        ),
    }
    for src_ll, dst_air in air_specs.values():
        subprocess.run([llvm_as, str(src_ll), '-o', str(dst_air)], check=True)

    cargo_toml = rust_dir / 'Cargo.toml'
    cargo_toml.write_text('\n'.join([
        '[package]',
        'name = "adreno-metal-bridge"',
        'version = "0.1.0"',
        'edition = "2024"',
        'rust-version = "1.98"',
        '[workspace]',
        '[lib]',
        'crate-type = ["staticlib"]',
        'path = ' + json.dumps(str(ADRENO_METAL / 'bridge/NativeMetalBridge.rs')),
        '[dependencies]',
        'metal2vulkan = { path = ' + json.dumps(str(m2v / 'crates/metal2vulkan')) + ', features = ["ash"] }',
        'metal2vulkan-runtime = { path = ' + json.dumps(str(m2v / 'crates/metal2vulkan-runtime')) + ' }',
        'libc = "0.2"',
        'sha2 = { version = "0.10", features = ["asm"] }',
        '[profile.release]',
        'panic = "unwind"',
        'debug = 1',
        'lto = "fat"',
        'codegen-units = 1',
        '',
    ]))

    (rust_dir / '.cargo/config.toml').unlink(missing_ok=True)

    sdk = subprocess.check_output(['xcrun', '--sdk', 'iphoneos', '--show-sdk-path'], text=True).strip()
    clang_bin = subprocess.check_output(['xcrun', '--sdk', 'iphoneos', '--find', 'clang'], text=True).strip()
    clangxx_bin = subprocess.check_output(['xcrun', '--sdk', 'iphoneos', '--find', 'clang++'], text=True).strip()
    res_dir = subprocess.check_output([clang_bin, '-print-resource-dir'], text=True).strip()

    tree_sha = subprocess.check_output(['git', '-C', str(m2v), 'diff', 'HEAD'], text=True)
    runtime_id = hashlib.sha256((pin + '\n' + tree_sha).encode()).hexdigest()[:32]
    rust_target_dir = rust_dir / 'target'

    rust_env = dict(
        os.environ,
        RUSTC=str(RUST_BIN / 'rustc'),
        CARGO_HOME=str(rust_dir / 'cargo-home'),
        CARGO_BUILD_JOBS='4',
        CARGO_INCREMENTAL='0',
        IPHONEOS_DEPLOYMENT_TARGET='26.0',
        MACOSX_DEPLOYMENT_TARGET='14.0',
        PAUTHTEST_SYSROOT=sdk,
        PAUTHTEST_RESOURCE_DIR=res_dir,
        CC_arm64e_apple_ios_pauth=clang_bin,
        CFLAGS_arm64e_apple_ios_pauth=f'-target arm64e-apple-ios26.0 -isysroot {sdk}',
        RUSTFLAGS='-Zpointer-authentication=+calls,+return-addresses,+auth-traps,+intrinsics',
        NMB_COMPONENT_ID=metal_commit,
        NMB_RUNTIME_ID=runtime_id,
        NMB_FIXTURE_AIR=str(air_specs['NMB_FIXTURE_AIR'][1]),
        NMB_FC_AIR=str(air_specs['NMB_FC_AIR'][1]),
        NMB_SCANOUT_AIR=str(air_specs['NMB_SCANOUT_AIR'][1]),
        NMB_YCBCR_AIR=str(air_specs['NMB_YCBCR_AIR'][1]),
    )
    print(f'Building Rust metal2vulkan bridge ({metal_commit[:12]}, runtime={runtime_id})...')
    subprocess.run(
        [
            str(RUST_BIN / 'cargo'),
            'build',
            '--release',
            '--manifest-path',
            str(cargo_toml),
            '--target',
            str(TARGET_JSON),
            '-Zjson-target-spec',
            '-Zbuild-std=std,panic_unwind',
            '--target-dir',
            str(rust_target_dir),
        ],
        env=rust_env,
        cwd=rust_dir,
        check=True,
    )
    bridge_lib = rust_target_dir / 'arm64e-apple-ios-pauth/release/libadreno_metal_bridge.a'
    if not bridge_lib.is_file():
        raise FileNotFoundError(f'Missing built Rust bridge archive: {bridge_lib}')

    metal_build_id = compute_metal_build_id()
    plugin_obj = OUT / 'NativeAdrenoMetalPlugin.o'
    frontend_obj = OUT / 'NativeBridgeMetalFrontend.o'

    common_cxx = [
        clangxx_bin,
        '-target', 'arm64e-apple-ios26.0',
        '-isysroot', sdk,
        '-O2',
        '-fstack-protector-strong',
        '-std=c++17',
        '-fobjc-arc',
        '-Wno-deprecated-declarations',
        f'-DNATIVE_METAL_BUILD_ID="{metal_build_id}"',
    ]

    print('Compiling K80 NativeAdrenoMetalPlugin.mm...')
    subprocess.run(
        [
            *common_cxx,
            '-I', str(ADRENO_METAL),
            '-I', str(K80_METAL_DIR),
            '-I', str(K80_METAL_ABI),
            '-I', str(VULKAN_INC),
            '-c', str(K80_METAL_PLUGIN_SRC),
            '-o', str(plugin_obj),
        ],
        check=True,
    )

    print('Compiling upstream NativeBridgeMetalFrontend.mm...')
    subprocess.run(
        [
            *common_cxx,
            '-I', str(ADRENO_METAL),
            '-I', str(K80_METAL_ABI),
            '-I', str(VULKAN_INC),
            '-c', str(ADRENO_METAL / 'NativeBridgeMetalFrontend.mm'),
            '-o', str(frontend_obj),
        ],
        check=True,
    )

    bundle = OUT / 'NativeAdrenoMetal.bundle'
    if bundle.exists():
        shutil.rmtree(bundle)
    bundle.mkdir(parents=True)

    exe = bundle / 'NativeAdrenoMetal'
    print('Linking NativeAdrenoMetal.bundle executable...')
    subprocess.run(
        [
            clangxx_bin,
            '-target', 'arm64e-apple-ios26.0',
            '-isysroot', sdk,
            '-bundle',
            str(plugin_obj),
            str(frontend_obj),
            str(bridge_lib),
            '-Wl,-dead_strip',
            '-lobjc',
            '-framework', 'Foundation',
            '-framework', 'Metal',
            '-framework', 'IOSurface',
            '-framework', 'IOKit',
            '-o', str(exe),
        ],
        check=True,
    )
    subprocess.run(['strip', '-x', str(exe)], check=True)

    turnip_dst = bundle / 'libvulkan_freedreno.dylib'
    shutil.copyfile(TURNIP_DYLIB, turnip_dst)
    subprocess.run(['strip', '-x', str(turnip_dst)], check=True)
    subprocess.run([sys.executable, str(UPSTREAM / 'scripts/macho-self-bind-weak-imports.py'), str(turnip_dst)], check=True)
    subprocess.run(
        ['codesign', '--force', '--sign', '-', '--timestamp=none', '--pagesize', '4096', '--identifier', 'org.blu-sharky.turnip', str(turnip_dst)],
        check=True,
    )
    turnip_cs = subprocess.check_output(['codesign', '--display', '--verbose=4', str(turnip_dst)], stderr=subprocess.STDOUT, text=True)
    turnip_cdhash = re.search(r'^CDHash=([a-f0-9]{40})$', turnip_cs, re.M).group(1)

    (bundle / 'Info.plist').write_bytes(
        plistlib.dumps(
            {
                'CFBundleIdentifier': 'org.unixnu.zorn.NativeAdrenoMetal',
                'CFBundleExecutable': 'NativeAdrenoMetal',
                'CFBundlePackageType': 'BNDL',
                'CFBundleVersion': '1',
                'CFBundleShortVersionString': '1',
                'MinimumOSVersion': '26.0',
                'NSPrincipalClass': 'NativeAdrenoMetalDevice',
            },
            fmt=plistlib.FMT_XML,
        )
    )
    turnip_uuid_out = subprocess.check_output(['xcrun', 'dwarfdump', '--uuid', str(turnip_dst)], text=True)
    turnip_uuid = re.search(r'UUID:\s+([0-9a-fA-F-]{36})', turnip_uuid_out).group(1).replace('-', '').lower()
    (bundle / 'gpu-build.json').write_text(
        json.dumps(
            {
                'metal_source_sha256': metal_build_id,
                'target': 'ios26',
                'component': metal_commit,
                'runtime': runtime_id,
                'turnip_uuid': turnip_uuid,
                'cache_build': f'{runtime_id}-{turnip_uuid}',
            },
            indent=2,
        )
        + '\n'
    )

    subprocess.run(
        ['codesign', '--force', '--sign', '-', '--timestamp=none', '--pagesize', '4096', '--identifier', 'org.unixnu.zorn.NativeAdrenoMetal', str(bundle)],
        check=True,
    )
    subprocess.run(['codesign', '--verify', '--strict', str(bundle)], check=True)
    bundle_cs = subprocess.check_output(['codesign', '--display', '--verbose=4', str(bundle)], stderr=subprocess.STDOUT, text=True)
    cdhash = re.search(r'^CDHash=([a-f0-9]{40})$', bundle_cs, re.M).group(1)
    if 'Page size=4096' not in bundle_cs:
        raise ValueError(f'Bundle signature must use 4 KiB pages:\n{bundle_cs}')

    hdr = subprocess.check_output([llvm_readobj, '--file-headers', '--macho-version-min', str(exe)], text=True)
    if 'CPU_SUBTYPE_ARM64E' not in hdr or 'Platform: ios' not in hdr or 'Version: 26.0' not in hdr:
        raise ValueError(f'Unexpected NativeAdrenoMetal Mach-O headers:\n{hdr}')
    undef = subprocess.check_output([llvm_nm, '-u', str(exe)], text=True)
    (OUT / 'undefined.txt').write_text(undef)

    coderes = bundle / '_CodeSignature/CodeResources'
    plist_file = bundle / 'Info.plist'
    buildjson_file = bundle / 'gpu-build.json'

    asm = OUT / 'ZornMetalBundleData.S'
    asm.write_text(
        '.section __DATA,__const\n'
        '.p2align 4\n'
        '.globl _zorn_metal_plugin_start\n.globl _zorn_metal_plugin_end\n'
        '.globl _zorn_metal_turnip_start\n.globl _zorn_metal_turnip_end\n'
        '.globl _zorn_metal_plist_start\n.globl _zorn_metal_plist_end\n'
        '.globl _zorn_metal_buildjson_start\n.globl _zorn_metal_buildjson_end\n'
        '.globl _zorn_metal_coderes_start\n.globl _zorn_metal_coderes_end\n'
        '_zorn_metal_plugin_start:\n'
        f'    .incbin "{exe}"\n'
        '_zorn_metal_plugin_end:\n'
        '_zorn_metal_turnip_start:\n'
        f'    .incbin "{turnip_dst}"\n'
        '_zorn_metal_turnip_end:\n'
        '_zorn_metal_plist_start:\n'
        f'    .incbin "{plist_file}"\n'
        '_zorn_metal_plist_end:\n'
        '_zorn_metal_buildjson_start:\n'
        f'    .incbin "{buildjson_file}"\n'
        '_zorn_metal_buildjson_end:\n'
        '_zorn_metal_coderes_start:\n'
        f'    .incbin "{coderes}"\n'
        '_zorn_metal_coderes_end:\n'
    )
    obj = OUT / 'ZornMetalBundleData.o'
    subprocess.run(
        [clang_bin, '-target', 'arm64e-apple-ios26.0', '-c', '-x', 'assembler-with-cpp', str(asm), '-o', str(obj)],
        check=True,
    )

    (OUT / 'trust.json').write_text(
        json.dumps(
            {
                'bundle': str(bundle),
                'cdhash': cdhash,
                'turnip_cdhash': turnip_cdhash,
                'plugin_bytes': exe.stat().st_size,
                'turnip_bytes': turnip_dst.stat().st_size,
                'metal_commit': metal_commit,
                'translator_commit': pin,
                'runtime_id': runtime_id,
            },
            indent=2,
        )
        + '\n'
    )
    print(f'SUCCESS: NativeAdrenoMetal={exe.stat().st_size} B (cdhash={cdhash}), Turnip={turnip_dst.stat().st_size} B (cdhash={turnip_cdhash})')
    print(f'OBJECT: {obj} ({obj.stat().st_size} B)')


if __name__ == '__main__':
    main()
