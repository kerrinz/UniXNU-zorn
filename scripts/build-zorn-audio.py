#!/usr/bin/env python3
"""Compile K80 SM8650 audio probe objects for linking into the writable kernel.

Usage:
  build-zorn-audio.py <output-dir> --c-recipe <c.command.json> --cxx-recipe <cxx.command.json>

Prints one line "OBJ <path>" per compiled object.
"""
import argparse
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


def main() -> None:
    repo = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    parser.add_argument('--c-recipe', type=Path, required=True)
    parser.add_argument('--cxx-recipe', type=Path, required=True)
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

    objects: list[Path] = []
    for src in c_sources:
        obj = out / f'zorn_audio_{src.stem}.o'
        cmd = adapt_command(c_recipe['arguments'], src, obj, False, includes)
        compile_unit(cmd, c_recipe['cwd'], out / f'zorn_audio_{src.stem}.log')
        objects.append(obj)

    for src in cxx_sources:
        obj = out / f'zorn_audio_{src.stem}.cpo'
        cmd = adapt_command(cxx_recipe['arguments'], src, obj, True, includes)
        compile_unit(cmd, cxx_recipe['cwd'], out / f'zorn_audio_{src.stem}.log')
        objects.append(obj)

    for obj in objects:
        print(f'OBJ {obj}')


if __name__ == '__main__':
    main()
