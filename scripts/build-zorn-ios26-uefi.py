#!/usr/bin/env python3
"""Build Redmi K80 (zorn) iOS 26.6.2 (23G90) UEFI bootloader pieces from source.

Builds the three UEFI artifacts required by package-zorn-ios26-boot.py without
relying on any prebuilt binaries or local historical out/ directories:
  1. UniXNU.efi       - Official UniXNU boot manager + BSD-2-Clause-Patent ReturnPolicy
  2. DarwinBoot26.efi - K80 iOS 26 (Darwin 25) PAC + adaptive 12 GiB UEFI loader
  3. SILICIUM_UEFI.fd - 3 MiB Redmi K80 Mu-Silicium UEFI FD (ZORN_RMTFS_WINDOW=1)
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

REPO = Path(__file__).resolve().parents[1]
WORKSPACE = REPO.parent
UPSTREAMS_JSON = REPO / 'profiles/os/ios-26.6.2-23G90/from-scratch-upstreams.json'
UEFI_PATCH_ROOT = REPO / 'patches/ios26-from-scratch/uefi'
UEFI_FD_BYTES = 0x300000
DEFAULT_SOURCE_DATE_EPOCH = '1793980800'


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open('rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def verify_pe_aarch64(path: Path, label: str) -> None:
    data = path.read_bytes()
    if len(data) < 0x100 or data[:2] != b'MZ':
        raise ValueError(f'{label}: missing MZ header ({path})')
    pe_off = int.from_bytes(data[0x3c:0x40], 'little')
    if pe_off + 6 > len(data) or data[pe_off:pe_off + 4] != b'PE\0\0':
        raise ValueError(f'{label}: missing PE header ({path})')
    machine = int.from_bytes(data[pe_off + 4:pe_off + 6], 'little')
    if machine != 0xaa64:
        raise ValueError(f'{label}: expected AArch64 PE (0xaa64), got 0x{machine:x} ({path})')


def run(cmd, cwd=None, env=None, log_path: Path | None = None):
    cmd = [str(c) for c in cmd]
    if log_path is not None:
        log_path.parent.mkdir(parents=True, exist_ok=True)
        with log_path.open('w') as logf:
            res = subprocess.run(cmd, cwd=cwd, env=env, stdout=logf, stderr=subprocess.STDOUT)
        if res.returncode != 0:
            tail = log_path.read_text(errors='replace').splitlines()[-60:]
            sys.stderr.write('\n'.join(tail) + '\n')
            raise subprocess.CalledProcessError(res.returncode, cmd)
        return
    subprocess.run(cmd, cwd=cwd, env=env, check=True)


def load_upstreams() -> dict:
    return json.loads(UPSTREAMS_JSON.read_text())['upstreams']


def prepare_toolchain(work_dir: Path, llvm_bin: Path | None) -> Path:
    tc_dir = work_dir / 'toolchain'
    tc_dir.mkdir(parents=True, exist_ok=True)
    search_dirs = []
    if llvm_bin is not None:
        search_dirs.append(llvm_bin.resolve())
    for d in (
        Path('/opt/homebrew/opt/llvm/bin'),
        Path('/opt/homebrew/bin'),
        Path('/usr/local/opt/llvm/bin'),
        Path('/usr/local/bin'),
    ):
        if d.is_dir():
            search_dirs.append(d)

    def find_tool(name: str) -> Path:
        for d in search_dirs:
            cand = d / name
            if cand.exists() and os.access(cand, os.X_OK):
                return cand.resolve()
        found = shutil.which(name)
        if found:
            return Path(found).resolve()
        raise FileNotFoundError(
            f'Missing LLVM/LLD tool {name!r}. Install with: brew install llvm lld '
            f'(or pass --llvm-bin <dir>).'
        )

    for tool in ('clang', 'lld-link', 'llvm-lib', 'llvm-rc'):
        target = find_tool(tool)
        link = tc_dir / tool
        if link.is_symlink() or link.exists():
            link.unlink()
        link.symlink_to(target)
    return tc_dir


def resolve_or_clone_mu_basecore(
    explicit: Path | None,
    unixnu: Path,
    mu_silicium: Path | None,
    upstreams_dir: Path,
    jobs: int,
) -> Path:
    spec = load_upstreams()['mu_basecore']
    candidates = []
    if explicit is not None:
        candidates.append(explicit.resolve())
    feeds_dir = unixnu / 'out/feeds'
    if feeds_dir.is_dir():
        candidates.extend(sorted(feeds_dir.glob('mu_basecore-*')))
    if mu_silicium is not None:
        candidates.append(mu_silicium / 'Mu_Basecore')
    candidates.append(upstreams_dir / 'mu_basecore')

    basecore = None
    for cand in candidates:
        if (cand / 'MdePkg/MdePkg.dec').is_file() and (cand / 'BaseTools/Conf/tools_def.template').is_file():
            basecore = cand.resolve()
            break

    if basecore is None:
        dest = upstreams_dir / 'mu_basecore'
        dest.parent.mkdir(parents=True, exist_ok=True)
        print(f'[uefi] Cloning mu_basecore ({spec["commit"][:12]}) -> {dest}')
        run(['git', 'clone', '--filter=blob:none', spec['url'], dest])
        run(['git', '-C', dest, 'checkout', spec['commit']])
        submods = spec.get('submodules', [])
        if submods:
            run(['git', '-C', dest, 'submodule', 'update', '--init', '--depth', '1', *submods])
        basecore = dest.resolve()

    c_bin = basecore / 'BaseTools/Source/C/bin'
    if not (c_bin / 'GenFfs').is_file() or not (c_bin / 'GenFv').is_file():
        print(f'[uefi] Building mu_basecore BaseTools C utilities -> {c_bin}')
        run(['make', '-C', basecore / 'BaseTools/Source/C', f'-j{jobs}'])
    return basecore


def resolve_or_clone_mu_silicium(explicit: Path | None, upstreams_dir: Path) -> Path:
    spec = load_upstreams()['Mu-Silicium']
    candidates = []
    if explicit is not None:
        candidates.append(explicit.resolve())
    candidates.extend([
        WORKSPACE.parent / 'Mu-Silicium',
        WORKSPACE / 'Mu-Silicium',
        upstreams_dir / 'Mu-Silicium',
    ])
    for cand in candidates:
        if (cand / 'Silicon/Qualcomm/LanaiPkg/LanaiPkg.dsc.inc').is_file():
            return cand.resolve()

    dest = upstreams_dir / 'Mu-Silicium'
    dest.parent.mkdir(parents=True, exist_ok=True)
    print(f'[uefi] Cloning Mu-Silicium ({spec["commit"][:12]}) -> {dest}')
    run(['git', 'clone', spec['url'], dest])
    run(['git', '-C', dest, 'checkout', spec['commit']])
    run(['git', '-C', dest, 'submodule', 'update', '--init', '--recursive', '--depth', '1'])
    return dest.resolve()


def prepare_edk2_conf(basecore: Path, conf_dir: Path) -> None:
    conf_dir.mkdir(parents=True, exist_ok=True)
    tmpl = basecore / 'BaseTools/Conf'
    for src_name, dst_name in (
        ('tools_def.template', 'tools_def.txt'),
        ('build_rule.template', 'build_rule.txt'),
        ('target.template', 'target.txt'),
    ):
        shutil.copyfile(tmpl / src_name, conf_dir / dst_name)


def replace_once(text: str, old: str, new: str, label: str) -> str:
    count = text.count(old)
    if count != 1:
        raise ValueError(f'{label}: expected 1 match for patch anchor, found {count}')
    return text.replace(old, new, 1)


def stage_patched_unixnu_pkg(unixnu: Path, stage_pkg_root: Path) -> Path:
    src_pkg = unixnu / 'package/UniXNUPkg'
    if not (src_pkg / 'UniXNUPkg.dsc').is_file():
        raise FileNotFoundError(
            f'Official UniXNU package not found at {src_pkg}. Pass --unixnu <path/to/UniXNU>.'
        )
    dst_pkg = stage_pkg_root / 'UniXNUPkg'
    if dst_pkg.exists():
        shutil.rmtree(dst_pkg)
    dst_pkg.parent.mkdir(parents=True, exist_ok=True)
    shutil.copytree(src_pkg, dst_pkg)

    lib_dir = dst_pkg / 'Library/UniXNULib'
    shutil.copyfile(
        UEFI_PATCH_ROOT / 'unixnu-return-policy/ReturnPolicy.h',
        lib_dir / 'ReturnPolicy.h',
    )

    inf_path = lib_dir / 'UniXNULib.inf'
    inf_text = inf_path.read_text()
    if 'ReturnPolicy.h' not in inf_text:
        inf_text = replace_once(
            inf_text,
            '  Internal.h\n',
            '  Internal.h\n  ReturnPolicy.h\n',
            'UniXNULib.inf',
        )
        inf_path.write_text(inf_text)

    hdr_path = lib_dir / 'Internal.h'
    hdr_text = hdr_path.read_text()
    if 'ResetOnReturn' not in hdr_text:
        hdr_text = replace_once(
            hdr_text,
            '  UINTN          FallbackTimeout;  ///< Used when Timeout < 0 and no input exists.\n',
            '  UINTN          FallbackTimeout;  ///< Used when Timeout < 0 and no input exists.\n'
            '  BOOLEAN        ResetOnReturn;    ///< Explicit one-attempt boot profile.\n'
            '  UINTN          ReturnTimeout;    ///< Error visibility before reset, 1..30 seconds.\n',
            'Internal.h',
        )
        hdr_path.write_text(hdr_text)

    cfg_path = lib_dir / 'Config.c'
    cfg_text = cfg_path.read_text()
    if 'ReturnPolicy.h' not in cfg_text:
        cfg_text = replace_once(
            cfg_text,
            '#include "Internal.h"\n',
            '#include "Internal.h"\n#include "ReturnPolicy.h"\n',
            'Config.c include',
        )
        cfg_text = replace_once(
            cfg_text,
            '  Config->ConnectAll      = TomlGetBoolean (Boot, "connect_all", TRUE);\n',
            '  Config->ConnectAll      = TomlGetBoolean (Boot, "connect_all", TRUE);\n'
            '  if (!UniXNUParseReturnPolicy (TomlGetString (Boot, "on_return", "menu"),\n'
            '        TomlGetInteger (Boot, "return_timeout", 10), &Config->ResetOnReturn, &Config->ReturnTimeout)) {\n'
            '    ConfigError (Config, "[boot] on_return must be menu/reset and return_timeout 1..30 seconds");\n'
            '  }\n',
            'Config.c parse',
        )
        cfg_path.write_text(cfg_text)

    main_path = lib_dir / 'Main.c'
    main_text = main_path.read_text()
    if 'ReturnPolicy.h' not in main_text:
        main_text = replace_once(
            main_text,
            '#include "Internal.h"\n',
            '#include "Internal.h"\n#include "ReturnPolicy.h"\n',
            'Main.c include',
        )
        main_text = replace_once(
            main_text,
            'EFI_STATUS\nEFIAPI\nUniXNURun (\n',
            'STATIC VOID\nDrawReturnedBoot (VOID *Context, EFI_STATUS Status, UINTN Seconds)\n{\n'
            '  CHAR16 Line[192];\n'
            '  UnicodeSPrint (Line, sizeof (Line), L"Boot returned: %r. Reset in %u s", Status, (UINT32)Seconds);\n'
            '  UniXNUUiDrawStatus ((UNIXNU_UI *)Context, 0, Line);\n'
            '}\n\n'
            'EFI_STATUS\nEFIAPI\nUniXNURun (\n',
            'Main.c DrawReturnedBoot',
        )
        main_text = replace_once(
            main_text,
            '    gBS->SetWatchdogTimer (0, 0, 0, NULL);\n    Countdown = FALSE;\n',
            '    gBS->SetWatchdogTimer (0, 0, 0, NULL);\n'
            '    if (Config.ResetOnReturn) {\n'
            '      return UniXNUResetAfterReturn (Config.ReturnTimeout, Status, DrawReturnedBoot, &Ui);\n'
            '    }\n'
            '    Countdown = FALSE;\n',
            'Main.c ResetOnReturn',
        )
        main_path.write_text(main_text)

    return stage_pkg_root


def base_edk2_env(basecore: Path, tc_dir: Path, workspace: Path, conf_dir: Path, packages_path: list[Path]) -> dict:
    env = dict(os.environ)
    basetools = basecore / 'BaseTools'
    wrappers = basetools / 'BinWrappers/PosixLike'
    c_bin = basetools / 'Source/C/bin'
    env.update({
        'WORKSPACE': str(workspace),
        'EDK_TOOLS_PATH': str(basetools),
        'CONF_PATH': str(conf_dir),
        'PACKAGES_PATH': ':'.join(str(p) for p in packages_path),
        'PYTHON_COMMAND': sys.executable,
        'PYTHONDONTWRITEBYTECODE': '1',
        'CLANG_BIN': str(tc_dir) + '/',
        'SOURCE_DATE_EPOCH': os.environ.get('SOURCE_DATE_EPOCH', DEFAULT_SOURCE_DATE_EPOCH),
        'PATH': f'{wrappers}:{c_bin}:{os.environ.get("PATH", "")}',
    })
    return env


def build_manager(basecore: Path, tc_dir: Path, pkg_root: Path, work_dir: Path, out_dir: Path, jobs: int) -> Path:
    mgr_work = work_dir / 'manager'
    conf_dir = mgr_work / 'Conf'
    prepare_edk2_conf(basecore, conf_dir)
    env = base_edk2_env(basecore, tc_dir, mgr_work, conf_dir, [pkg_root, basecore])
    build_bin = basecore / 'BaseTools/BinWrappers/PosixLike/build'
    log_path = mgr_work / 'build.log'
    print(f'[uefi] Building UniXNU.efi (manager) ...')
    run(
        [
            build_bin,
            '-p', 'UniXNUPkg/UniXNUPkg.dsc',
            '-m', 'UniXNUPkg/Application/UniXNU/UniXNU.inf',
            '-a', 'AARCH64',
            '-b', 'DEBUG',
            '-t', 'CLANGPDB',
            '-n', str(jobs),
        ],
        cwd=mgr_work,
        env=env,
        log_path=log_path,
    )
    built = mgr_work / 'Build/UniXNU/DEBUG_CLANGPDB/AARCH64/UniXNU.efi'
    verify_pe_aarch64(built, 'UniXNU.efi')
    dst = out_dir / 'UniXNU.efi'
    shutil.copyfile(built, dst)
    print(f'[uefi] UniXNU.efi OK ({dst.stat().st_size} B, sha256={sha256_file(dst)[:16]}...)')
    return dst


def build_darwinboot(basecore: Path, tc_dir: Path, pkg_root: Path, work_dir: Path, out_dir: Path, jobs: int) -> Path:
    db_work = work_dir / 'darwinboot'
    src_root = db_work / 'src'
    dst_pkg = src_root / 'DarwinBootPkg'
    if dst_pkg.exists():
        shutil.rmtree(dst_pkg)
    dst_pkg.parent.mkdir(parents=True, exist_ok=True)
    shutil.copytree(UEFI_PATCH_ROOT / 'darwinboot26/DarwinBootPkg', dst_pkg)

    conf_dir = db_work / 'Conf'
    prepare_edk2_conf(basecore, conf_dir)
    env = base_edk2_env(basecore, tc_dir, db_work, conf_dir, [src_root, pkg_root, basecore])
    build_bin = basecore / 'BaseTools/BinWrappers/PosixLike/build'
    log_path = db_work / 'build.log'
    print(f'[uefi] Building DarwinBoot26.efi (adaptive 12 GiB PAC loader) ...')
    run(
        [
            build_bin,
            '-p', 'DarwinBootPkg/DarwinBoot26Offline.dsc',
            '-m', 'DarwinBootPkg/Driver/DarwinBoot.inf',
            '-a', 'AARCH64',
            '-b', 'DEBUG',
            '-t', 'CLANGPDB',
            '-n', str(jobs),
        ],
        cwd=db_work,
        env=env,
        log_path=log_path,
    )
    built = db_work / 'Build/DarwinBoot26Offline/DEBUG_CLANGPDB/AARCH64/DarwinBoot.efi'
    verify_pe_aarch64(built, 'DarwinBoot26.efi')
    dst = out_dir / 'DarwinBoot26.efi'
    shutil.copyfile(built, dst)
    print(f'[uefi] DarwinBoot26.efi OK ({dst.stat().st_size} B, sha256={sha256_file(dst)[:16]}...)')
    return dst


def build_fd(
    basecore: Path,
    tc_dir: Path,
    pkg_root: Path,
    uefi_zorn: Path,
    mu_silicium: Path,
    work_dir: Path,
    out_dir: Path,
    jobs: int,
) -> Path:
    src_zorn_pkg = uefi_zorn / 'Platforms/Xiaomi/zornPkg'
    if not (src_zorn_pkg / 'zorn.dsc').is_file():
        raise FileNotFoundError(
            f'zornPkg not found at {src_zorn_pkg}. Pass --uefi-zorn <path/to/uefi-zorn>.'
        )
    fd_work = work_dir / 'fd'
    staged_pkgs = fd_work / 'Packages'
    staged_zorn = staged_pkgs / 'zornPkg'
    if staged_zorn.exists():
        shutil.rmtree(staged_zorn)
    staged_pkgs.mkdir(parents=True, exist_ok=True)
    shutil.copytree(src_zorn_pkg, staged_zorn)

    build_out_dir = fd_work / 'Build/zorn26Platform'
    dsc_path = staged_zorn / 'zorn.dsc'
    dsc_text = dsc_path.read_text()
    dsc_text = replace_once(
        dsc_text,
        'Build/zornPkg',
        str(build_out_dir),
        'zorn.dsc OUTPUT_DIRECTORY',
    )
    dsc_text = dsc_text.replace(
        'DarwinBootPkg/Driver/DarwinBoot.inf',
        '# Matching DarwinBoot26 is loaded once from the isolated payload.',
    )
    dsc_path.write_text(dsc_text)

    fdf_path = staged_zorn / 'zorn.fdf'
    fdf_text = fdf_path.read_text()
    fdf_text = fdf_text.replace(
        'INF DarwinBootPkg/Driver/DarwinBoot.inf',
        '# Matching DarwinBoot26 is loaded once from the isolated payload.',
    )
    fdf_path.write_text(fdf_text)

    conf_dir = fd_work / 'Conf'
    prepare_edk2_conf(basecore, conf_dir)
    packages_path = [
        staged_pkgs,
        mu_silicium,
        mu_silicium / 'Platforms/Xiaomi',
        pkg_root,
        basecore,
        mu_silicium / 'Common/Mu',
        mu_silicium / 'Common/Mu_OEM_Sample',
        mu_silicium / 'Silicon/Qualcomm',
        mu_silicium / 'Silicon/Silicium',
        mu_silicium / 'Silicium-ACPI',
        mu_silicium / 'Silicium-ACPI/Platforms/Xiaomi',
        mu_silicium / 'Silicium-ACPI/Silicon/Qualcomm',
    ]
    env = base_edk2_env(basecore, tc_dir, mu_silicium, conf_dir, packages_path)
    build_bin = basecore / 'BaseTools/BinWrappers/PosixLike/build'
    log_path = fd_work / 'build.log'
    print(f'[uefi] Building 3 MiB SILICIUM_UEFI.fd (ZORN_RMTFS_WINDOW=1) ...')
    run(
        [
            build_bin,
            '-p', str(dsc_path),
            '-a', 'AARCH64',
            '-b', 'DEBUG',
            '-t', 'CLANGPDB',
            '-n', str(jobs),
            '-D', 'FD_BASE=0xa7100000',
            '-D', 'FD_SIZE=0x300000',
            '-D', 'FD_BLOCKS=768',
            '-D', 'ENABLE_SECUREBOOT=0',
            '-D', 'DEVICE_MODEL=0',
            '-D', 'MEMORY_PROTECTION=TRUE',
            '-D', 'SHIP_MODE=FALSE',
            '-D', 'BUILDID_STRING=zorn26-platform-from-scratch',
            '-D', 'ZORN_RMTFS_WINDOW=1',
        ],
        cwd=mu_silicium,
        env=env,
        log_path=log_path,
    )
    built_fd = build_out_dir / 'DEBUG_CLANGPDB/FV/SILICIUM_UEFI.fd'
    if not built_fd.is_file() or built_fd.stat().st_size != UEFI_FD_BYTES:
        actual = built_fd.stat().st_size if built_fd.is_file() else 0
        raise ValueError(f'SILICIUM_UEFI.fd: expected {UEFI_FD_BYTES} B, got {actual} B ({built_fd})')
    zorn_mods = [
        p for p in (build_out_dir / 'DEBUG_CLANGPDB').rglob('ZornBootMemoryDxe.efi')
        if p.parent.name == 'OUTPUT'
    ]
    if len(zorn_mods) != 1:
        raise ValueError(f'Expected 1 compiled ZornBootMemoryDxe.efi, found {len(zorn_mods)}')
    verify_pe_aarch64(zorn_mods[0], 'ZornBootMemoryDxe.efi')
    dst = out_dir / 'SILICIUM_UEFI.fd'
    shutil.copyfile(built_fd, dst)
    print(f'[uefi] SILICIUM_UEFI.fd OK ({dst.stat().st_size} B, sha256={sha256_file(dst)[:16]}...)')
    return dst


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        '--targets',
        default='all',
        help='comma-separated targets: manager,darwinboot,fd or all (default: all)',
    )
    parser.add_argument(
        '--out',
        type=Path,
        default=WORKSPACE / 'out/zorn-ios26-from-scratch/uefi',
        help='output directory for built UEFI binaries',
    )
    parser.add_argument('--unixnu', type=Path, default=WORKSPACE / 'UniXNU', help='official UniXNU repo root')
    parser.add_argument('--uefi-zorn', type=Path, default=WORKSPACE / 'uefi-zorn', help='uefi-zorn repo root')
    parser.add_argument('--mu-basecore', type=Path, default=None, help='existing mu_basecore checkout')
    parser.add_argument('--mu-silicium', type=Path, default=None, help='existing Mu-Silicium checkout (for fd)')
    parser.add_argument('--llvm-bin', type=Path, default=None, help='directory containing clang/lld-link/llvm-lib/llvm-rc')
    parser.add_argument('--jobs', type=int, default=max(1, min(os.cpu_count() or 4, 8)))
    args = parser.parse_args()

    wanted = ['manager', 'darwinboot', 'fd'] if args.targets == 'all' else [
        t.strip() for t in args.targets.split(',') if t.strip()
    ]
    valid = {'manager', 'darwinboot', 'fd'}
    bad = [t for t in wanted if t not in valid]
    if bad or not wanted:
        parser.error(f'Invalid --targets: {args.targets!r} (valid: manager, darwinboot, fd, all)')

    out_dir = args.out.resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    work_dir = out_dir / 'work'
    work_dir.mkdir(parents=True, exist_ok=True)
    upstreams_dir = out_dir.parent / 'upstreams'

    tc_dir = prepare_toolchain(work_dir, args.llvm_bin)
    mu_silicium = None
    if 'fd' in wanted:
        mu_silicium = resolve_or_clone_mu_silicium(args.mu_silicium, upstreams_dir)
    basecore = resolve_or_clone_mu_basecore(
        args.mu_basecore, args.unixnu.resolve(), mu_silicium, upstreams_dir, args.jobs
    )

    pkg_root = stage_patched_unixnu_pkg(args.unixnu.resolve(), work_dir / 'package')

    manifest = {
        'mu_basecore': str(basecore),
        'mu_silicium': str(mu_silicium) if mu_silicium else None,
        'artifacts': {},
    }
    if 'manager' in wanted:
        p = build_manager(basecore, tc_dir, pkg_root, work_dir, out_dir, args.jobs)
        manifest['artifacts']['UniXNU.efi'] = {'path': str(p), 'bytes': p.stat().st_size, 'sha256': sha256_file(p)}
    if 'darwinboot' in wanted:
        p = build_darwinboot(basecore, tc_dir, pkg_root, work_dir, out_dir, args.jobs)
        manifest['artifacts']['DarwinBoot26.efi'] = {'path': str(p), 'bytes': p.stat().st_size, 'sha256': sha256_file(p)}
    if 'fd' in wanted:
        p = build_fd(
            basecore, tc_dir, pkg_root, args.uefi_zorn.resolve(), mu_silicium, work_dir, out_dir, args.jobs
        )
        manifest['artifacts']['SILICIUM_UEFI.fd'] = {'path': str(p), 'bytes': p.stat().st_size, 'sha256': sha256_file(p)}

    (out_dir / 'uefi-manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    print(f'[uefi] Manifest written -> {out_dir / "uefi-manifest.json"}')


if __name__ == '__main__':
    main()
