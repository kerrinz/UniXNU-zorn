#!/usr/bin/env python3
"""Compile K80 SM8650 audio probe objects for linking into the writable kernel.

Usage:
  build-zorn-audio.py <output-dir> --c-recipe <c.command.json> --cxx-recipe <cxx.command.json>

Prints one line "OBJ <path>" per compiled object.
"""
import argparse
import hashlib
import os
import json
import subprocess
from pathlib import Path


def adapt_command(args: list[str], src: Path, obj: Path, is_cxx: bool, includes: list[Path]) -> list[str]:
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
        cmd.append(a)
        i += 1

    lang = '-xc++' if is_cxx else '-xc'
    cmd += [lang, str(src), '-o', str(obj)]
    cmd += ['-Os', '-mgeneral-regs-only', '-Wno-unused-parameter', '-Wno-unused-function', '-Wno-error']
    if is_cxx:
        cmd += ['-DUNIXNU_IOS26=1']
    else:
        cmd += ['-std=gnu11']
    for inc in includes:
        cmd += ['-I', str(inc)]
    return cmd


def compile_unit(cmd: list[str], cwd: str, log_path: Path) -> None:
    log_path.with_suffix('.command.json').write_text(json.dumps({'arguments': cmd, 'cwd': cwd}, indent=2) + '\n')
    res = subprocess.run(cmd, cwd=cwd, text=True, capture_output=True)
    log_path.write_text(res.stdout + res.stderr)
    if res.returncode != 0:
        raise SystemExit(f'Compile failed ({log_path}):\n{res.stderr[-4000:]}')


def modem_poll(source: Path, audio_dir: Path, out: Path) -> Path:
    """Isolate the MPSS receiver from the shared ADSP/PMIC codec."""
    # Bundled in drivers/ZornAudio/QcomGlink.c (BSD-2-Clause-Patent,
    # originally adapted from lonzzi/UniXNU-houji 98bc0960).
    raw = source.read_bytes()
    if hashlib.sha256(raw).hexdigest() != '3d7e18c2cae2c6136b1b7bf43f8d69e49c99ed8e60d3ee7cd98c37891df9b1ba':
        raise ValueError('Unexpected MPSS GLINK source')
    if (audio_dir / 'QcomGlink.h').read_bytes() != (source.with_suffix('.h')).read_bytes():
        raise ValueError('MPSS GLINK ABI mismatch')
    # Retain the FIFO helpers, channel progress and receiver. The shared
    # object still supplies the public FIFO, init, channel and send APIs.
    s = raw.decode()
    s = s[:s.index('uint32_t qcom_glink_rx_avail(')] + s[s.index('static void rx_peek('):]
    s = s[:s.index('void qcom_glink_init(')] + s[s.index('static QcomGlinkChannel *by_lcid('):]
    s = s[:s.index('int qcom_glink_send(')]
    s = s.replace('int qcom_glink_poll(QcomGlink *g)', 'int zorn_mpss_glink_poll(QcomGlink *g, unsigned *acks)')
    s = s.replace('receive_one(QcomGlink *g)', 'receive_one(QcomGlink *g, unsigned *acks)')
    s = s.replace('receive_one(g)', 'receive_one(g, acks)')
    s = s.replace('            g->unknown_opens++;',
                  '            #include "ZornMpssOpen.inc"\n            g->unknown_opens++;')
    target = out / 'ZornMpssGlink.c'
    target.write_text(s)
    return target


def main() -> None:
    repo = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    parser.add_argument('--c-recipe', type=Path, required=True)
    parser.add_argument('--cxx-recipe', type=Path, required=True)
    parser.add_argument('--with-mpss', action='store_true',
                        help='build MPSS GLINK and IPA SMMU objects using the bundled QcomGlink.c')
    args = parser.parse_args()

    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=True)
    audio_dir = repo / 'drivers/ZornAudio'

    c_recipe = json.loads(args.c_recipe.read_text())
    cxx_recipe = json.loads(args.cxx_recipe.read_text())

    includes = [audio_dir]
    c_sources = [
        audio_dir / 'GeniI2c.c',
        audio_dir / 'ShengGpr.c',
        audio_dir / 'ShengAudioReach.c',
    ]
    cxx_sources = [
        audio_dir / 'ZornAudioProbe26.cpp',
        audio_dir / 'ZornAudioService.cpp',
        audio_dir / 'ZornModemFirmware.cpp',
        audio_dir / 'ZornAdsp.cpp',
        audio_dir / 'ZornAdspTransport.cpp',
    ]

    env_modem = os.environ.get('ZORN_MPSS_GLINK_SOURCE')
    if env_modem == '1' or (args.with_mpss and not env_modem):
        modem_source = str(audio_dir / 'QcomGlink.c')
    else:
        modem_source = env_modem
    kit = repo.parent / 'UniXNU/kits/ArmSmmu4K'
    # Keep audio independently linkable when Iris is absent.
    ipa_api = """Build BuildUpper EncodeContext ValidateContextReadback ProgramDisabledContext
        ObserveOwnedContext SynchronizeOwnedContext SyncContextTlb SyncContextTlbPages
        InvalidateAllOwnedContext WriteContextTtbr0 DisableOwnedContext LivePrepare LiveAudit
        LiveUpdate LiveAuditContext LiveUpdateContext LiveUpdateContextBatch LiveMapContextBatchExclusive
        CheckFaultedStreams AttachStreams ObserveStreams ObserveOwnedStreams FaultStreams"""
    ipa_flags = [f'-DArmSmmu4K{name}=ZornIpa{name}' for name in ipa_api.split()]
    if modem_source:
        includes.append(kit)
        includes.append(repo.parent / 'UniXNU/drivers/QcomBaseband/ipa')
        c_sources.extend(kit / f'ArmSmmu4K{x}.c' for x in ('', 'Context', 'Program', 'Live', 'Streams'))
        c_sources.append(modem_poll(Path(modem_source), audio_dir, out))

    objects: list[Path] = []
    for src in c_sources:
        obj = out / f'zorn_audio_{src.stem}.o'
        cmd = adapt_command(c_recipe['arguments'], src, obj, False, includes)
        if src.parent == kit:
            cmd.extend(ipa_flags)
        compile_unit(cmd, c_recipe['cwd'], out / f'zorn_audio_{src.stem}.log')
        objects.append(obj)

    for src in cxx_sources:
        obj = out / f'zorn_audio_{src.stem}.cpo'
        cmd = adapt_command(cxx_recipe['arguments'], src, obj, True, includes)
        if modem_source and src.name == 'ZornAdspTransport.cpp':
            cmd.extend(['-DZORN_MPSS_PASSIVE_OPEN=1', '-DZORN_MPSS_IPA_TABLES=1', '-DZORN_QCOM_BASEBAND=1', *ipa_flags])
        compile_unit(cmd, cxx_recipe['cwd'], out / f'zorn_audio_{src.stem}.log')
        objects.append(obj)

    for obj in objects:
        print(f'OBJ {obj}')


if __name__ == '__main__':
    main()
