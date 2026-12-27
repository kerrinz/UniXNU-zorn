#!/usr/bin/env python3
"""Prepare Redmi K80 (zorn) iOS 26.6.2 (23G90) HFSX root, PID 1, and SHNGDATA install inputs.

Bridges a stock iPhone18,1_26.6.2_23G90_Restore.ipsw and open-source upstreams
to a ready-to-install 32 GiB HFSX root image, freestanding persistent-Data PID 1,
33-block SHNGDATA Data header, and non-destructive unixnu install plan.

Safety: this script NEVER flashes a phone, NEVER writes to Android userdata/boot,
and NEVER modifies any connected device.
"""
import argparse
import ast
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import runpy
import shutil
import stat
import subprocess
import sys
import tempfile
import uuid
import zipfile

REPO = Path(__file__).resolve().parents[1]
WORKSPACE = REPO.parent
RAMBLOCK_DIR = REPO / 'patches/storage/ios26-unixnu-ramblock'
PID1_BASE_PATCH = REPO / 'patches/ios26-from-scratch/k80-pid1-base.patch'
UPSTREAMS_JSON = REPO / 'profiles/os/ios-26.6.2-23G90/from-scratch-upstreams.json'
ROOT_BYTES = 34359738368  # 32 GiB (8,388,608 x 4 KiB)
BLOCK_BYTES = 4096
HFS_UUID_NAMESPACE = uuid.UUID('B3E20F39-F292-11D6-97A4-00306543ECAC')


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open('rb') as f:
        for chunk in iter(lambda: f.read(4 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def run(cmd, cwd=None, check=True):
    cmd = [str(c) for c in cmd]
    return subprocess.run(cmd, cwd=cwd, check=check)


def detect_sdk(explicit: str | None = None) -> Path:
    if explicit:
        return Path(explicit).resolve(strict=True)
    p = subprocess.check_output(['xcrun', '--sdk', 'iphoneos', '--show-sdk-path'], text=True).strip()
    return Path(p).resolve(strict=True)


def extract_embedded_seed_bytes() -> bytes:
    inc = REPO / 'native/ios26/storage/ZornRetainedPackedSeed26.inc'
    txt = inc.read_text()
    chunks = re.findall(r'"((?:\\.|[^"\\])*)"', txt)
    if not chunks:
        raise ValueError(f'Failed to parse embedded seed bytes from {inc}')
    return b''.join(ast.literal_eval('b"' + c + '"') for c in chunks)


def resolve_hakios(sources_dir: Path, out_dir: Path) -> Path:
    for cand in (
        sources_dir / 'hakios-reference',
        sources_dir / 'hakios-arm64e-dada',
        out_dir.parent / 'upstreams/hakios-arm64e-dada',
        out_dir / 'upstreams/hakios-arm64e-dada',
    ):
        if (cand / 'userland/userland/src/init.c').is_file():
            return cand.resolve()
    spec = json.loads(UPSTREAMS_JSON.read_text())['upstreams']['hakios-arm64e-dada']
    dest = out_dir / 'upstreams/hakios-arm64e-dada'
    dest.parent.mkdir(parents=True, exist_ok=True)
    print(f'[install] Cloning hakios-arm64e-dada ({spec["commit"][:12]}) -> {dest}')
    run(['git', 'clone', spec['url'], dest])
    run(['git', '-C', dest, 'checkout', spec['commit']])
    return dest.resolve()


def stage_check_tools() -> dict:
    checks = {}
    required = [
        ('xcrun', 'Xcode Command Line Tools'),
        ('clang', 'Xcode Command Line Tools'),
        ('hdiutil', 'macOS built-in'),
        ('newfs_hfs', 'macOS built-in'),
        ('diskutil', 'macOS built-in'),
        ('aea', 'macOS built-in (Apple Encrypted Archive)'),
        ('codesign', 'macOS built-in'),
        ('openssl', 'macOS built-in / brew install openssl'),
        ('git', 'Xcode CLT / brew install git'),
        ('adb', 'brew install android-platform-tools'),
        ('fastboot', 'brew install android-platform-tools'),
    ]
    brew_tools = [
        ('lld-link', ['/opt/homebrew/bin/lld-link', '/usr/local/bin/lld-link'], 'brew install lld'),
        ('llvm-lib', ['/opt/homebrew/opt/llvm/bin/llvm-lib', '/usr/local/opt/llvm/bin/llvm-lib'], 'brew install llvm'),
        ('bison', ['/opt/homebrew/opt/bison/bin/bison', '/usr/local/opt/bison/bin/bison'], 'brew install bison (GNU bison >= 3.x)'),
        ('meson', ['/opt/homebrew/bin/meson', '/usr/local/bin/meson', str(WORKSPACE / 'UniXNU/.cache/mesa-venv/bin/meson')], 'brew install meson (or python3 -m venv + pip install meson)'),
        ('ninja', ['/opt/homebrew/bin/ninja', '/usr/local/bin/ninja'], 'brew install ninja'),
        ('rustc', [str(Path.home() / '.cargo/bin/rustc')], 'rustup toolchain install nightly'),
        ('cargo', [str(Path.home() / '.cargo/bin/cargo')], 'rustup toolchain install nightly'),
        ('ipsw', ['/opt/homebrew/bin/ipsw', '/usr/local/bin/ipsw'], 'brew install blacktop/tap/ipsw (optional if supplying AEA keys)'),
    ]
    missing_req = []
    for name, hint in required:
        found = shutil.which(name)
        checks[name] = {'found': found, 'required': True, 'hint': hint}
        if not found:
            missing_req.append((name, hint))
    for name, extra_paths, hint in brew_tools:
        found = None
        for ep in extra_paths:
            if Path(ep).is_file():
                found = ep
                break
        if not found:
            found = shutil.which(name)
        checks[name] = {'found': found, 'required': name != 'ipsw', 'hint': hint}
        if not found and name != 'ipsw':
            missing_req.append((name, hint))
    try:
        sdk = str(detect_sdk())
    except Exception:
        sdk = None
        missing_req.append(('iPhoneOS SDK', 'Install Xcode with iOS SDK'))
    checks['iphoneos_sdk'] = {'found': sdk, 'required': True}
    print(json.dumps(checks, indent=2))
    if missing_req:
        print('\nMissing required tools:', file=sys.stderr)
        for name, hint in missing_req:
            print(f'  - {name}: {hint}', file=sys.stderr)
    else:
        print('\n[check-tools] All required host tools present.')
    return checks


def stage_extract_ipsw(
    ipsw_path: Path,
    out_dir: Path,
    os_aea_key: str | None,
    sysos_aea_key: str | None,
) -> dict:
    ipsw_path = ipsw_path.resolve(strict=True)
    vol_dir = out_dir / 'ipsw-volumes'
    vol_dir.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(ipsw_path) as zf:
        bm = plistlib.loads(zf.read('BuildManifest.plist'))
        ver = bm.get('ProductVersion')
        bld = bm.get('ProductBuildVersion')
        prods = bm.get('SupportedProductTypes', [])
        if ver != '26.6.2' or bld != '23G90' or 'iPhone18,1' not in prods:
            raise ValueError(
                f'Expected iPhone18,1 iOS 26.6.2 (23G90) IPSW, got {prods} {ver} ({bld})'
            )
        bi = bm['BuildIdentities'][0]
        wanted = {
            'OS': bi['Manifest']['OS']['Info']['Path'],
            'Cryptex1,SystemOS': bi['Manifest']['Cryptex1,SystemOS']['Info']['Path'],
            'Cryptex1,AppOS': bi['Manifest']['Cryptex1,AppOS']['Info']['Path'],
        }
        extracted = {}
        for comp, member in wanted.items():
            dst = vol_dir / Path(member).name
            if not dst.is_file():
                print(f'[extract-ipsw] Extracting {comp}: {member} -> {dst}')
                with zf.open(member) as src, dst.open('wb') as outf:
                    shutil.copyfileobj(src, outf, 8 << 20)
            extracted[comp] = dst

    decrypted = {'Cryptex1,AppOS': str(extracted['Cryptex1,AppOS'])}
    key_map = {'OS': os_aea_key, 'Cryptex1,SystemOS': sysos_aea_key}
    ipsw_bin = shutil.which('ipsw')
    pending = []
    for comp in ('OS', 'Cryptex1,SystemOS'):
        src_aea = extracted[comp]
        if not src_aea.name.endswith('.aea'):
            decrypted[comp] = str(src_aea)
            continue
        dst_dmg = vol_dir / src_aea.name[:-4]
        if dst_dmg.is_file():
            decrypted[comp] = str(dst_dmg)
            continue
        key = key_map[comp]
        if key:
            print(f'[extract-ipsw] Decrypting {src_aea.name} with supplied AEA key ...')
            run(['/usr/bin/aea', 'decrypt', '-i', src_aea, '-o', dst_dmg, '-key-value', f'base64:{key}'])
            decrypted[comp] = str(dst_dmg)
        elif ipsw_bin:
            print(f'[extract-ipsw] Decrypting {src_aea.name} via ipsw fw aea ...')
            run([ipsw_bin, 'fw', 'aea', str(src_aea), '--output', str(vol_dir)])
            if dst_dmg.is_file():
                decrypted[comp] = str(dst_dmg)
            else:
                pending.append((comp, str(src_aea), str(dst_dmg)))
        else:
            pending.append((comp, str(src_aea), str(dst_dmg)))

    report = {
        'ipsw': str(ipsw_path),
        'version': ver,
        'build': bld,
        'extracted': {k: str(v) for k, v in extracted.items()},
        'decrypted': decrypted,
        'pending_aea_decryption': pending,
    }
    (vol_dir / 'ipsw-volumes.json').write_text(json.dumps(report, indent=2) + '\n')
    if pending:
        print('\n[extract-ipsw] Extracted raw volumes, but AEA decryption needs ipsw CLI or --os-aea-key / --systemos-aea-key:')
        print('  Install ipsw: brew install blacktop/tap/ipsw')
        for comp, src_a, dst_d in pending:
            print(f'  Decrypt {comp}: aea decrypt -i {src_a} -o {dst_d} -key-value base64:<FCS_KEY>')
    else:
        print(f'[extract-ipsw] PASS -> {vol_dir / "ipsw-volumes.json"}')
    return report


def stage_build_pid1(sources_dir: Path, out_dir: Path, sdk_override: str | None) -> dict:
    hakios = resolve_hakios(sources_dir, out_dir)
    sdk = detect_sdk(sdk_override)
    pid1_dir = out_dir / 'pid1'
    pid1_dir.mkdir(parents=True, exist_ok=True)
    src_init = hakios / 'userland/userland/src/init.c'
    libmini = hakios / 'userland/userland/libmini'

    base_init = pid1_dir / 'init-base.c'
    shutil.copyfile(src_init, base_init)
    run(['patch', '-p1', '-i', str(PID1_BASE_PATCH), str(base_init)])

    mod = runpy.run_path(str(RAMBLOCK_DIR / 'build-data-init.py'))
    final_src = mod['modify'](
        base_init.read_text(),
        isolated_migration=False,
        stock_persona_init=True,
        persona_volume_dir=True,
        retained_apfs=False,
    )
    init_c = pid1_dir / 'init.c'
    init_c.write_text(final_src)

    init_bin = pid1_dir / 'init'
    cmd = [
        'xcrun', 'clang',
        '-arch', 'arm64e',
        '-miphoneos-version-min=26.0',
        '-Os',
        '-isysroot', str(sdk),
        '-static', '-nostdlib', '-ffreestanding', '-fno-builtin', '-fno-stack-protector',
        '-I', str(libmini),
        '-I', str(RAMBLOCK_DIR),
        '-Wl,-e,_start',
        '-Wl,-pagezero_size,0x100000000',
        '-Wl,-dead_strip',
        str(init_c),
        str(libmini / 'mini.c'),
        str(libmini / 'start.S'),
        '-o', str(init_bin),
    ]
    print(f'[build-pid1] Compiling freestanding K80 PID 1 -> {init_bin}')
    run(cmd)
    undef = subprocess.check_output(['xcrun', 'nm', '-u', str(init_bin)], text=True).strip()
    if undef:
        raise RuntimeError(f'PID 1 has unresolved symbols:\n{undef}')
    run(['/usr/bin/codesign', '--force', '--sign', '-', '--timestamp=none', '--pagesize', '4096', str(init_bin)])
    run(['/usr/bin/codesign', '--verify', '--strict', str(init_bin)])
    cs_info = subprocess.check_output(
        ['/usr/bin/codesign', '--display', '--verbose=4', str(init_bin)],
        stderr=subprocess.STDOUT,
        text=True,
    )
    m_cd = re.search(r'^CDHash=([a-f0-9]{40})$', cs_info, re.M)
    cdhash = m_cd.group(1) if m_cd else None
    receipt = {
        'binary': str(init_bin),
        'bytes': init_bin.stat().st_size,
        'sha256': sha256_file(init_bin),
        'cdhash': cdhash,
        'stock_persona_init': True,
        'persona_volume_dir': True,
    }
    (pid1_dir / 'pid1-receipt.json').write_text(json.dumps(receipt, indent=2) + '\n')
    print(f'[build-pid1] PASS ({receipt["bytes"]} B, cdhash={cdhash})')
    return receipt


def stage_build_data_header(out_dir: Path) -> dict:
    data_dir = out_dir / 'data'
    data_dir.mkdir(parents=True, exist_ok=True)
    seed_bytes = extract_embedded_seed_bytes()
    seed_sha = hashlib.sha256(seed_bytes).hexdigest()

    encoder = data_dir / 'encode-data-header'
    run([
        'xcrun', 'clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-O2',
        '-I', str(REPO / 'native/ios26/storage'),
        str(RAMBLOCK_DIR / 'encode-data-header.cpp'),
        '-o', str(encoder),
    ])
    hdr_bytes = subprocess.check_output([str(encoder), seed_sha, '4'])
    if len(hdr_bytes) != BLOCK_BYTES or hdr_bytes[:8] != b'SHNGDATA':
        raise RuntimeError(f'Unexpected SHNGDATA header output ({len(hdr_bytes)} B)')

    hdr_path = data_dir / 'shngdata-header.bin'
    hdr_path.write_bytes(hdr_bytes)
    init33_path = data_dir / 'shngdata-init-33blocks.bin'
    init33_path.write_bytes(hdr_bytes + bytes(32 * BLOCK_BYTES))

    manifest = {
        'seed_bytes': len(seed_bytes),
        'seed_sha256': seed_sha,
        'data_gib': 4,
        'header_path': str(hdr_path),
        'header_bytes': len(hdr_bytes),
        'header_sha256': hashlib.sha256(hdr_bytes).hexdigest(),
        'init_33blocks_path': str(init33_path),
        'init_33blocks_bytes': init33_path.stat().st_size,
        'init_33blocks_sha256': sha256_file(init33_path),
        'unixnu_relative_lba': 59 * 262144,
    }
    (data_dir / 'data-header-manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    print(
        f'[build-data-header] PASS (seed={seed_sha[:16]}..., '
        f'33-block init={init33_path.stat().st_size} B -> {init33_path})'
    )
    return manifest


def _attach_dmg(dmg: Path, mountpoint: Path, readonly: bool = True, raw: bool = False) -> str:
    mountpoint.mkdir(parents=True, exist_ok=True)
    cmd = ['hdiutil', 'attach', '-nobrowse', '-plist']
    if readonly:
        cmd.append('-readonly')
    if raw:
        cmd.extend(['-imagekey', 'diskimage-class=CRawDiskImage'])
    cmd.extend(['-mountpoint', str(mountpoint), str(dmg)])
    raw_plist = subprocess.check_output(cmd)
    info = plistlib.loads(raw_plist)
    return info['system-entities'][0]['dev-entry']


def _detach(dev: str) -> None:
    subprocess.run(['hdiutil', 'detach', '-force', dev], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def _generate_var_skel(os_mount: Path, out_skel: Path, out_files_root: Path) -> None:
    """Build /redwood/etc/var.skel from the IPSW OS /private/var tree + K80 first-boot entries."""
    lines = ['# Auto-generated K80 iOS 26 /private/var template']
    var_root = os_mount / 'private/var'
    seen_dirs = set()
    if var_root.is_dir():
        for dirpath, dirnames, filenames in os.walk(var_root, followlinks=False):
            rel_dir = Path(dirpath).relative_to(var_root)
            posix_dir = '/private/var' if str(rel_dir) == '.' else '/private/var/' + rel_dir.as_posix()
            st = os.lstat(dirpath)
            if posix_dir != '/private/var':
                lines.append(f'd\t{stat.S_IMODE(st.st_mode):o}\t{st.st_uid}\t{st.st_gid}\t{posix_dir}')
                seen_dirs.add(posix_dir)
            for name in sorted(dirnames):
                p = Path(dirpath) / name
                if p.is_symlink():
                    lines.append(f'l\t{os.readlink(p)}\t{posix_dir}/{name}')
            for name in sorted(filenames):
                p = Path(dirpath) / name
                if p.is_symlink():
                    lines.append(f'l\t{os.readlink(p)}\t{posix_dir}/{name}')

    sess_cfg = json.loads((RAMBLOCK_DIR / 'session-directories.json').read_text())
    extra_dirs = list(sess_cfg.get('selected_missing_directories', [])) + [
        'keybags/backup',
        'PersonaVolumes',
        'containers/Shared/SystemGroup',
        'containers/Bundle',
        'containers/Data/System',
        'mobile/Containers',
        'mobile/Documents',
        'mobile/Library/Preferences',
        'mobile/tmp',
        'db/com.apple.xpc.launchd',
        'db/diagnostics/timesync',
        'db/uuidtext',
    ]
    for d in extra_dirs:
        parts = Path(d).parts
        for i in range(1, len(parts) + 1):
            cur = '/private/var/' + '/'.join(parts[:i])
            if cur not in seen_dirs:
                mode, uid, gid = ('1777', 501, 501) if cur.endswith('/mobile/tmp') else (
                    ('755', 33, 33) if cur.endswith('/containers/Bundle') else ('755', 0, 0)
                )
                lines.append(f'd\t{mode}\t{uid}\t{gid}\t{cur}')
                seen_dirs.add(cur)

    pref_rel = '/var/mobile/Library/Preferences/com.apple.purplebuddy.plist'
    pref_dst = out_files_root / pref_rel.lstrip('/')
    pref_dst.parent.mkdir(parents=True, exist_ok=True)
    pref_dst.write_bytes(plistlib.dumps({
        'SetupDone': True,
        'SetupFinishedAllSteps': True,
        'SetupVersion': 11,
        'daemonizeNeedsToRun': False,
    }, fmt=plistlib.FMT_BINARY))
    lines.append(f'f\t644\t501\t501\t/private{pref_rel}\t{pref_rel}')

    wd_rel = '/var/db/com.apple.xpc.launchd/disabled.plist'
    wd_dst = out_files_root / wd_rel.lstrip('/')
    wd_dst.parent.mkdir(parents=True, exist_ok=True)
    wd_dst.write_bytes(plistlib.dumps({'com.apple.watchdogd': True}, fmt=plistlib.FMT_BINARY))
    lines.append(f'f\t644\t0\t0\t/private{wd_rel}\t{wd_rel}')

    out_skel.parent.mkdir(parents=True, exist_ok=True)
    out_skel.write_text('\n'.join(lines) + '\n')


def stage_build_root(
    out_dir: Path,
    os_dmg: Path,
    systemos_dmg: Path,
    appos_dmg: Path,
    pid1_bin: Path,
) -> dict:
    root_dir = out_dir / 'root'
    root_dir.mkdir(parents=True, exist_ok=True)
    root_img = root_dir / 'ios26-root.hfsx'
    if root_img.exists():
        raise FileExistsError(f'Refusing to overwrite existing root image: {root_img}')

    print(f'[build-root] Creating 32 GiB HFSX image -> {root_img}')
    with root_img.open('wb') as f:
        f.truncate(ROOT_BYTES)

    raw_plist = subprocess.check_output([
        'hdiutil', 'attach', '-imagekey', 'diskimage-class=CRawDiskImage',
        '-nomount', '-plist', str(root_img),
    ])
    root_dev = plistlib.loads(raw_plist)['system-entities'][0]['dev-entry']
    attached = [root_dev]
    try:
        run(['/sbin/newfs_hfs', '-s', '-J', '-b', str(BLOCK_BYTES), '-v', 'iOS26Root', root_dev])
        with tempfile.TemporaryDirectory(dir=root_dir, prefix='mnt-') as td:
            td_p = Path(td)
            mnt_root = td_p / 'root'
            mnt_os = td_p / 'os'
            mnt_sys = td_p / 'systemos'
            mnt_app = td_p / 'appos'
            mnt_root.mkdir()
            run(['mount', '-t', 'hfs', '-o', 'nobrowse', root_dev, str(mnt_root)])
            try:
                dev_os = _attach_dmg(os_dmg, mnt_os, readonly=True)
                attached.append(dev_os)
                dev_sys = _attach_dmg(systemos_dmg, mnt_sys, readonly=True)
                attached.append(dev_sys)
                dev_app = _attach_dmg(appos_dmg, mnt_app, readonly=True)
                attached.append(dev_app)

                print('[build-root] Copying OS volume -> / ...')
                run(['/usr/bin/ditto', str(mnt_os), str(mnt_root)])
                print('[build-root] Copying Cryptex1,SystemOS -> /System/Cryptexes/OS ...')
                (mnt_root / 'System/Cryptexes/OS').mkdir(parents=True, exist_ok=True)
                run(['/usr/bin/ditto', str(mnt_sys), str(mnt_root / 'System/Cryptexes/OS')])
                print('[build-root] Copying Cryptex1,AppOS -> /System/Cryptexes/App ...')
                (mnt_root / 'System/Cryptexes/App').mkdir(parents=True, exist_ok=True)
                run(['/usr/bin/ditto', str(mnt_app), str(mnt_root / 'System/Cryptexes/App')])

                stock_launchd = mnt_root / 'sbin/launchd'
                saved_launchd = mnt_root / 'sbin/launchd.ios'
                if stock_launchd.is_file() and not saved_launchd.exists():
                    shutil.move(str(stock_launchd), str(saved_launchd))
                redwood = mnt_root / 'redwood'
                (redwood / 'sbin').mkdir(parents=True, exist_ok=True)
                (redwood / 'etc').mkdir(parents=True, exist_ok=True)
                shutil.copy2(pid1_bin, redwood / 'sbin/init')
                (redwood / 'sbin/init').chmod(0o755)
                shutil.copy2(pid1_bin, mnt_root / 'sbin/launchd')
                (mnt_root / 'sbin/launchd').chmod(0o755)
                (redwood / 'etc/rc').write_text('exec /sbin/launchd.ios\n')
                _generate_var_skel(mnt_os, redwood / 'etc/var.skel', redwood)

                print('[build-root] Verifying HFSX volume integrity ...')
                run(['/usr/sbin/diskutil', 'verifyVolume', str(mnt_root)])
            finally:
                subprocess.run(['/sbin/umount', str(mnt_root)], check=False)
    finally:
        for d in reversed(attached):
            _detach(d)

    with root_img.open('rb') as f:
        page = f.read(4096)
    vol_id = page[1128:1136]
    digest = bytearray(hashlib.md5(HFS_UUID_NAMESPACE.bytes + vol_id).digest())
    digest[6] = (digest[6] & 0x0f) | 0x30
    digest[8] = (digest[8] & 0x3f) | 0x80
    vol_uuid = str(uuid.UUID(bytes=bytes(digest)))
    img_sha = sha256_file(root_img)

    manifest = {
        'root_image': str(root_img),
        'root_bytes': ROOT_BYTES,
        'root_blocks': ROOT_BYTES // BLOCK_BYTES,
        'root_hfs_volume_id_hex': vol_id.hex(),
        'root_volume_uuid': vol_uuid,
        'root_image_sha256': img_sha,
        'pid1_binary': str(pid1_bin),
        'pid1_sha256': sha256_file(pid1_bin),
    }
    (root_dir / 'root-manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    print(f'[build-root] PASS -> {root_img} (uuid={vol_uuid}, sha256={img_sha[:16]}...)')
    return manifest


def stage_emit_install_plan(
    out_dir: Path,
    geom_path: Path,
    root_image: Path | None,
    data_init_33: Path | None,
    boot_img: Path | None,
) -> dict:
    geom = json.loads(geom_path.read_text())
    root_rel_lba = geom['root_relative_byte_start'] // BLOCK_BYTES
    data_rel_lba = geom['persistent_data_relative_lba']
    root_str = str(root_image.resolve()) if root_image else '<PATH_TO_32GIB_HFSX_ROOT_IMAGE>'
    data_str = str(data_init_33.resolve()) if data_init_33 else str(out_dir / 'data/shngdata-init-33blocks.bin')
    boot_str = str(boot_img.resolve()) if boot_img else str(out_dir / 'boot/boot.img')

    plan = {
        'device': 'Redmi K80 (zorn)',
        'target_partition': 'unixnu',
        'unixnu_first_lba': geom['unixnu_first_lba'],
        'unixnu_last_lba': geom['unixnu_last_lba'],
        'unixnu_unique_guid': geom['unixnu_unique_guid'],
        'root_write_unixnu_relative_lba': root_rel_lba,
        'root_write_bytes': geom['root_bytes'],
        'data_header_write_unixnu_relative_lba': data_rel_lba,
        'data_header_write_bytes': 33 * BLOCK_BYTES,
        'safety_notes': [
            'NEVER flash boot/init_boot or overwrite Android userdata.',
            'Always verify /dev/block/by-name/unixnu points to sda partition matching unixnu_unique_guid before dd.',
            'Use RAM-only `fastboot boot boot.img` so rebooting returns safely to Android/Recovery.',
        ],
    }
    (out_dir / 'install-plan.json').write_text(json.dumps(plan, indent=2) + '\n')

    cmd_lines = [
        '#!/usr/bin/env bash',
        '# Reference installation commands for Redmi K80 (zorn) iOS 26.6.2 (23G90).',
        '# Review carefully and run step-by-step in TWRP/Recovery; do NOT blindly execute.',
        'set -euo pipefail',
        '',
        'SERIAL="${1:?Usage: $0 <adb-recovery-serial>}"',
        f'ROOT_IMG="{root_str}"',
        f'DATA_HDR="{data_str}"',
        f'BOOT_IMG="{boot_str}"',
        '',
        'echo "1. Verify device is zorn in Recovery and unixnu partition exists:"',
        'adb -s "$SERIAL" shell \'getprop ro.product.device && ls -l /dev/block/by-name/unixnu\'',
        '',
        f'echo "2. Write 32 GiB HFSX root into /dev/block/by-name/unixnu @ 4 KiB block {root_rel_lba}:"',
        'echo "   (Uncomment once verified)"',
        f'# pv "$ROOT_IMG" | adb -s "$SERIAL" exec-in "dd of=/dev/block/by-name/unixnu bs=4096 seek={root_rel_lba} conv=notrunc"',
        '',
        f'echo "3. Initialize 33-block SHNGDATA persistent Data header @ 4 KiB block {data_rel_lba}:"',
        f'# adb -s "$SERIAL" exec-in "dd of=/dev/block/by-name/unixnu bs=4096 seek={data_rel_lba} count=33 conv=notrunc" < "$DATA_HDR"',
        '',
        'echo "4. Reboot to fastboot and RAM-only boot (NEVER fastboot flash!):"',
        '# adb -s "$SERIAL" reboot bootloader',
        '# fastboot -s "$SERIAL" boot "$BOOT_IMG"',
    ]
    sh_path = out_dir / 'install-commands.sh'
    sh_path.write_text('\n'.join(cmd_lines) + '\n')
    sh_path.chmod(0o755)
    print(f'[emit-install-plan] Wrote {out_dir / "install-plan.json"} and {sh_path}')
    return plan


def main() -> int:
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument(
        '--stage',
        choices=('check-tools', 'extract-ipsw', 'build-pid1', 'build-root', 'build-data-header', 'emit-install-plan'),
        required=True,
    )
    p.add_argument('--out', type=Path, default=WORKSPACE / 'out/zorn-ios26-from-scratch/install')
    p.add_argument('--sources', type=Path, default=WORKSPACE / 'references/ios26-build-inputs-20261107')
    p.add_argument('--sdk', type=str, default=None)
    p.add_argument('--ipsw', type=Path, default=None)
    p.add_argument('--os-aea-key', type=str, default=None)
    p.add_argument('--systemos-aea-key', type=str, default=None)
    p.add_argument('--os-dmg', type=Path, default=None)
    p.add_argument('--systemos-dmg', type=Path, default=None)
    p.add_argument('--appos-dmg', type=Path, default=None)
    p.add_argument('--pid1', type=Path, default=None)
    p.add_argument('--device-geometry', type=Path, default=None)
    p.add_argument('--root-image', type=Path, default=None)
    p.add_argument('--boot-img', type=Path, default=None)
    args = p.parse_args()

    out_dir = args.out.resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    if args.stage == 'check-tools':
        stage_check_tools()
    elif args.stage == 'extract-ipsw':
        if not args.ipsw:
            p.error('--stage extract-ipsw requires --ipsw <iPhone18,1_26.6.2_23G90_Restore.ipsw>')
        stage_extract_ipsw(args.ipsw, out_dir, args.os_aea_key, args.systemos_aea_key)
    elif args.stage == 'build-pid1':
        stage_build_pid1(args.sources.resolve(), out_dir, args.sdk)
    elif args.stage == 'build-data-header':
        stage_build_data_header(out_dir)
    elif args.stage == 'build-root':
        vol_dir = out_dir / 'ipsw-volumes'
        os_dmg = args.os_dmg or (vol_dir / '094-95416-090.dmg')
        sys_dmg = args.systemos_dmg or (vol_dir / '094-97238-092.dmg')
        app_dmg = args.appos_dmg or (vol_dir / '094-96441-094.dmg')
        pid1 = args.pid1 or (out_dir / 'pid1/init')
        for label, fp in (('OS dmg', os_dmg), ('SystemOS dmg', sys_dmg), ('AppOS dmg', app_dmg), ('PID 1', pid1)):
            if not fp.is_file():
                p.error(f'Missing {label}: {fp}')
        stage_build_root(out_dir, os_dmg.resolve(), sys_dmg.resolve(), app_dmg.resolve(), pid1.resolve())
    elif args.stage == 'emit-install-plan':
        if not args.device_geometry:
            p.error('--stage emit-install-plan requires --device-geometry <device-geometry.json>')
        data_init = out_dir / 'data/shngdata-init-33blocks.bin'
        stage_emit_install_plan(
            out_dir,
            args.device_geometry.resolve(),
            args.root_image,
            data_init if data_init.is_file() else None,
            args.boot_img,
        )
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
