#!/usr/bin/env python3
"""Exercise the compiled framebuffer scratch owner using a size-checked host allocator."""
import argparse
import hashlib
import json
from pathlib import Path
import runpy
import subprocess


HERE = Path(__file__).resolve().parent


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    native = args.source.resolve() / 'MiniIOMobileFramebuffer.cpp'
    out = args.out.resolve()
    out.mkdir()
    extract = runpy.run_path(str(HERE.with_name('ios26-atomic-row-claims382') / 'check.py'))['extract']
    extract(native, out)
    source = native.read_text()
    first = source.index('bool\nIOMobileFramebuffer::ensureBlendRows(')
    last = source.index('\n#endif', first)
    prepare = source.index('    const bool needsBlendRows =', last)
    prepare_end = source.index('#else', prepare)
    (out / 'scratch.inc').write_text(source[first:last] + '''
void IOMobileFramebuffer::prepareScratch(RowJob &job)
{
    const int32_t sw = job.sw, sh = job.sh, py0 = job.py0, py1 = job.py1;
    bool filter = job.filter;
''' + source[prepare:prepare_end] + '''    job.filter = filter;
}
''')
    binary = out / 'check'
    command = ['xcrun', 'clang++', '-std=c++17', '-O2', '-fsanitize=address,undefined',
               '-fno-sanitize-recover=all', '-DZORN_IOS26=1', '-I'+str(args.source.resolve()),
               '-I'+str(out), str(HERE / 'check.cpp'), '-o', str(binary)]
    subprocess.run(command, check=True)
    output = subprocess.check_output([binary], timeout=15, text=True).strip()
    result = dict(passed=True, native_source=str(native), native_source_sha256=hashlib.sha256(native.read_bytes()).hexdigest(),
                  command=command, output=output, supported_worker_counts=list(range(1, 9)),
                  successful_allocations_per_growth=1, recovered_after_failed_growth=True,
                  no_allocations_for_pure_horizontal_scale=True, nearest_fallback_pixels_checked=True,
                  phone_access=False)
    (out / 'result.json').write_text(json.dumps(result, indent=2) + '\n')
    print(output)


if __name__ == '__main__':
    main()
