#!/usr/bin/env python3
"""Compile QcomIris + K80 SM8650 video platform objects and embed vpu33_4v.mbn.

Usage:
  build-qcom-iris.py <output-dir> --c-recipe <c.command.json> --cxx-recipe <cxx.command.json> [--firmware <vpu33_4v.mbn>]

Prints one line "OBJ <path>" per compiled object.
"""
import argparse
import hashlib
import json
import subprocess
import sys
from pathlib import Path

EXPECTED_FW_SHA256 = '46b7c0b75a46174ecf07ca073e224cf1fb75a0fda92b29b45a874f1f0b6c407e'


def adapt_command(args: list[str], src: Path, obj: Path, is_cxx: bool, includes: list[Path], extra_defs: list[str]) -> list[str]:
    cmd: list[str] = []
    i = 0
    while i < len(args):
        a = args[i]
        if a in ('-o', '-MF', '-MT', '-MJ', '-iquote', '-ivfsoverlay'):
            i += 2
            continue
        if a in ('-MD', '-xc', '-xc++', '-Werror') or a.startswith('-Werror='):
            i += 1
            continue
        if i > 0 and args[i - 1] in ('-xc', '-xc++'):
            i += 1
            continue
        if a.endswith('.c') or a.endswith('.cpp'):
            i += 1
            continue
        if a.startswith('-W') and a not in ('-Wall', '-Wextra'):
            # Preserve XNU warning suppressions; strip strict promotion flags handled below.
            pass
        cmd.append(a)
        i += 1

    # Replace any trailing source arg if it wasn't matched by -xc/-xc++
    lang = '-xc++' if is_cxx else '-xc'
    cmd += [lang, str(src), '-o', str(obj)]
    cmd += ['-Os', '-mgeneral-regs-only', '-Wno-unused-parameter', '-Wno-unused-function', '-Wno-error']
    if not is_cxx:
        cmd += ['-std=gnu11']
    cmd += extra_defs
    for inc in includes:
        cmd += ['-I', str(inc)]
    return cmd


def compile_unit(cmd: list[str], cwd: str, log_path: Path) -> None:
    log_path.with_suffix('.command.json').write_text(json.dumps({'arguments': cmd, 'cwd': cwd}, indent=2) + '\n')
    res = subprocess.run(cmd, cwd=cwd, text=True, capture_output=True)
    log_path.write_text(res.stdout + res.stderr)
    if res.returncode != 0:
        raise SystemExit(f'Compile failed ({log_path}):\n{res.stderr[-4000:]}')


def build_firmware_object(fw_path: Path, out: Path) -> Path:
    data = fw_path.read_bytes()
    digest = hashlib.sha256(data).hexdigest()
    if digest != EXPECTED_FW_SHA256:
        raise SystemExit(f'Firmware SHA-256 mismatch for {fw_path}: got {digest}, expected {EXPECTED_FW_SHA256}')
    asm = out / 'zorn_iris_fw.S'
    obj = out / 'zorn_iris_fw.o'
    asm.write_text(
        '.section __DATA,__const\n'
        '.p2align 4\n'
        '.globl _zorn_iris_fw_start\n'
        '_zorn_iris_fw_start:\n'
        f'.incbin "{fw_path}"\n'
        '.globl _zorn_iris_fw_end\n'
        '_zorn_iris_fw_end:\n'
        '.byte 0\n'
    )
    cmd = ['xcrun', '--sdk', 'iphoneos', 'clang', '-target', 'arm64e-apple-ios26.0', '-mkernel', '-c', str(asm), '-o', str(obj)]
    res = subprocess.run(cmd, text=True, capture_output=True)
    (out / 'zorn_iris_fw.log').write_text(res.stdout + res.stderr)
    if res.returncode != 0:
        raise SystemExit(f'Firmware embed failed:\n{res.stderr[-2000:]}')
    return obj


def main() -> None:
    repo = Path(__file__).resolve().parents[1]
    workspace = repo.parent
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    parser.add_argument('--c-recipe', type=Path, required=True)
    parser.add_argument('--cxx-recipe', type=Path, required=True)
    parser.add_argument('--firmware', type=Path, default=workspace / 'out/zorn/iris-hfi-20261126/firmware-inventory/vpu33_4v.mbn')
    args = parser.parse_args()

    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=True)
    qcom_iris = repo / 'drivers/QcomIris'
    subprocess.run([sys.executable, str(qcom_iris / 'tools/fetch-sources.py'), '--offline'], check=True, stdout=subprocess.DEVNULL)

    c_recipe = json.loads(args.c_recipe.read_text())
    cxx_recipe = json.loads(args.cxx_recipe.read_text())

    iris_deps = qcom_iris / 'deps/linux/drivers/media/platform/qcom/iris'
    adreno_dir = workspace / 'UniXNU/drivers/Adreno740'
    smmu_kit = workspace / 'UniXNU/kits/ArmSmmu4K'
    if not (smmu_kit / 'ArmSmmu4KLive.h').is_file():
        raise SystemExit(f'Missing ArmSmmu4K kit at {smmu_kit}')
    if not (adreno_dir / 'NativeAdrenoMemory.h').is_file():
        raise SystemExit(f'Missing Adreno740 headers at {adreno_dir}')

    common_includes = [
        qcom_iris / 'include',
        qcom_iris / 'src',
        qcom_iris / 'shim',
        qcom_iris / 'kernel',
        iris_deps,
        repo / 'native/video/platform',
        repo / 'native/firmware',
        repo / 'native/wifi',
        repo / 'native/ios26',
        adreno_dir,
        smmu_kit,
    ]

    smmu_funcs = (
        'ArmSmmu4KBuild', 'ArmSmmu4KBuildUpper',
        'ArmSmmu4KEncodeContext', 'ArmSmmu4KValidateContextReadback',
        'ArmSmmu4KProgramDisabledContext', 'ArmSmmu4KObserveOwnedContext',
        'ArmSmmu4KSynchronizeOwnedContext', 'ArmSmmu4KSyncContextTlb',
        'ArmSmmu4KSyncContextTlbPages', 'ArmSmmu4KInvalidateAllOwnedContext',
        'ArmSmmu4KWriteContextTtbr0', 'ArmSmmu4KDisableOwnedContext',
        'ArmSmmu4KLivePrepare', 'ArmSmmu4KLiveAudit', 'ArmSmmu4KLiveUpdate',
        'ArmSmmu4KLiveAuditContext', 'ArmSmmu4KLiveUpdateContext',
        'ArmSmmu4KLiveUpdateContextBatch', 'ArmSmmu4KLiveMapContextBatchExclusive',
    )
    smmu_defs = [f'-D{fn}=QcomIris{fn[3:]}' for fn in smmu_funcs]

    c_sources = sorted((qcom_iris / 'src').glob('*.c')) + [
        iris_deps / 'iris_vpu_buffer.c',
        repo / 'native/video/platform/Sm8650VideoCc.c',
        repo / 'native/video/platform/Sm8650AppsSmmu.c',
        smmu_kit / 'ArmSmmu4K.c',
        smmu_kit / 'ArmSmmu4KContext.c',
        smmu_kit / 'ArmSmmu4KProgram.c',
        smmu_kit / 'ArmSmmu4KLive.c',
    ]
    cxx_sources = [
        qcom_iris / 'kernel/IrisMedia.cpp',
        qcom_iris / 'kernel/VtHost.cpp',
        qcom_iris / 'kernel/VtParavirt.cpp',
        repo / 'native/video/platform/ZornIrisDevice26.cpp',
    ]

    objects: list[Path] = []
    for src in c_sources:
        obj = out / f'zorn_iris_{src.stem}.o'
        cmd = adapt_command(c_recipe['arguments'], src, obj, False, common_includes, smmu_defs)
        compile_unit(cmd, c_recipe['cwd'], out / f'zorn_iris_{src.stem}.log')
        objects.append(obj)

    for src in cxx_sources:
        obj = out / f'zorn_iris_{src.stem}.cpo'
        cmd = adapt_command(cxx_recipe['arguments'], src, obj, True, common_includes, ['-DVT_NATIVE_KEXT=1'] + smmu_defs)
        compile_unit(cmd, cxx_recipe['cwd'], out / f'zorn_iris_{src.stem}.log')
        objects.append(obj)

    objects.append(build_firmware_object(args.firmware.resolve(), out))

    for obj in objects:
        print(f'OBJ {obj}')


if __name__ == '__main__':
    main()
