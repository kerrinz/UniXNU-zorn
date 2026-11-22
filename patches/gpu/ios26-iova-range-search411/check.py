#!/usr/bin/env python3
"""Compare the 23G90 IOVA range checks against the previous mapper."""

import argparse
import json
from pathlib import Path
import runpy
import subprocess


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
VM = 'direct-runtime/ZornGen7DirectVm26.cpp'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('parent', type=Path)
    parser.add_argument('candidate', type=Path)
    args = parser.parse_args()
    old, new = [(root/'source'/VM).read_text() for root in (args.parent, args.candidate)]
    extract = runpy.run_path(str(REPO/'scripts/check-ios26-packed-vm378.py'))['function']
    out = args.candidate/'host-tests/iova-range'
    out.mkdir(parents=True)
    methods = [extract(new, signature) for signature in (
        'static void reverse(', 'size_t ZornGen7DirectVm26::rangeLowerBound(',
        'bool ZornGen7DirectVm26::rangeOverlaps(', 'void ZornGen7DirectVm26::insert(',
        'void ZornGen7DirectVm26::erase(')]
    needle = '        const size_t middle = '
    assert methods[1].count(needle) == 1
    methods[1] = methods[1].replace(needle, '        ++binaryProbes;\n'+needle)
    overlap = extract(old, 'IOReturn ZornGen7DirectVm26::preflight(')
    begin = overlap.index('    for(size_t i=0;i<spanCount();++i) {')
    end = overlap.index('    if(a->config.output_bits', begin)
    loop = overlap[begin:end]
    assert loop.count('memory->bytes()') == loop.count('return kIOReturnBusy;') == 1
    loop = loop.replace('memory->bytes()', 'bytes').replace('return kIOReturnBusy;', 'return true;')
    loop = loop.replace('        /* Native addresses', '        ++linearProbes;\n        /* Native addresses')
    methods.append('bool ZornGen7DirectVm26::originalOverlap(unsigned upper, uint64_t iova, size_t bytes) const'
                   '\n{\n'+loop+'    return false;\n}')
    unmap = extract(new, 'IOReturn ZornGen7DirectVm26::unmap(')
    begin = unmap.index('    const size_t end = upper')
    end = unmap.index('    for(size_t i=0;i<spans;', begin)
    methods.append('int ZornGen7DirectVm26::locate(const ZornSmmuSparse4KRange *record, size_t spans,'
                   ' unsigned upper, size_t *out)\n{\n'+unmap[begin:end]+'    *out = at;\n    return 0;\n}')
    (out/'methods.inc').write_text('\n'.join(methods)+'\n')
    executable = out/'fixture'
    command = ['xcrun','clang++','-std=c++17','-O2','-g','-Wall','-Wextra','-Werror',
               '-fsanitize=address,undefined','-fno-sanitize-recover=all',
               '-I',str(out),str(HERE/'check.cpp'),'-o',str(executable)]
    subprocess.run(command, check=True)
    output = subprocess.check_output([str(executable)], text=True)
    print(output.strip())
    (out/'result.json').write_text(json.dumps(dict(passed=True, command=command, stdout=output.splitlines(),
        max_test_range_slots=262144, randomized_comparisons=32768, physical_screen_fps=None), indent=2)+'\n')


if __name__ == '__main__':
    main()
