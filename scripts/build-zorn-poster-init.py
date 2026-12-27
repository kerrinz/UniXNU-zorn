#!/usr/bin/env python3
"""Build signed libzornposter26.dylib and embed it into ZornPosterInitData.o for K80."""
import json
import os
from pathlib import Path
import re
import subprocess

WORKSPACE = Path(os.environ.get('UNIXNU_WORKSPACE', Path(__file__).resolve().parents[2]))
REPO = Path(__file__).resolve().parents[1]
SRC = REPO / 'native/ios26/ZornPosterInit26.c'
OUT = WORKSPACE / 'out/zorn/zorn-poster-init'


def main():
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, default=OUT, help='output directory')
    args = parser.parse_args()
    out_dir = args.out.resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    sdk = subprocess.check_output(['xcrun', '--sdk', 'iphoneos', '--show-sdk-path'], text=True).strip()
    clang_bin = subprocess.check_output(['xcrun', '--sdk', 'iphoneos', '--find', 'clang'], text=True).strip()

    dylib = out_dir / 'libzornposter26.dylib'
    subprocess.run(
        [
            clang_bin,
            '-target', 'arm64e-apple-ios26.0',
            '-isysroot', sdk,
            '-O2',
            '-fblocks',
            '-Wall', '-Wextra', '-Wno-unused-parameter',
            '-dynamiclib',
            '-install_name', '/System/Library/Extensions/NativeAdrenoMetal.bundle/libzornposter26.dylib',
            '-lobjc',
            '-framework', 'CoreFoundation',
            str(SRC),
            '-o', str(dylib),
        ],
        check=True,
    )

    subprocess.run(
        [
            'codesign', '--force', '--sign', '-', '--timestamp=none',
            '--pagesize', '4096', '--identifier', 'org.unixnu.zorn.posterinit',
            str(dylib),
        ],
        check=True,
    )
    subprocess.run(['codesign', '--verify', '--strict', str(dylib)], check=True)
    cs_info = subprocess.check_output(
        ['codesign', '--display', '--verbose=4', str(dylib)],
        stderr=subprocess.STDOUT,
        text=True,
    )
    cdhash = re.search(r'^CDHash=([a-f0-9]{40})$', cs_info, re.M).group(1)
    if 'Page size=4096' not in cs_info:
        raise ValueError(f'Dylib signature must use 4 KiB pages:\n{cs_info}')

    asm = out_dir / 'ZornPosterInitData.S'
    asm.write_text(
        '.section __DATA,__const\n'
        '.p2align 4\n'
        '.globl _zorn_poster_dylib_start\n'
        '.globl _zorn_poster_dylib_end\n'
        '_zorn_poster_dylib_start:\n'
        f'    .incbin "{dylib}"\n'
        '_zorn_poster_dylib_end:\n'
    )
    obj = out_dir / 'ZornPosterInitData.o'
    subprocess.run(
        [clang_bin, '-target', 'arm64e-apple-ios26.0', '-c', '-x', 'assembler-with-cpp', str(asm), '-o', str(obj)],
        check=True,
    )

    trust = out_dir / 'trust.json'
    trust.write_text(json.dumps({
        'dylib': str(dylib),
        'object': str(obj),
        'cdhash': cdhash,
        'bytes': dylib.stat().st_size,
    }, indent=2) + '\n')
    print(f'Built {dylib} ({dylib.stat().st_size} bytes, cdhash={cdhash})')
    print(f'Assembled {obj}')


if __name__ == '__main__':
    main()
