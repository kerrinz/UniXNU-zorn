#!/usr/bin/env python3
"""Compare exact pre-change and indexed VM diagnostic implementations."""

import argparse
import hashlib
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
    opts = parser.parse_args()
    out = opts.candidate/'host-tests/ib-mapping'
    out.mkdir(parents=True)
    prior = json.loads((opts.candidate/'prior-vm-inputs.json').read_text())
    index, = [Path(path) for path in prior if path.endswith('/NativeAdrenoHandleIndex.h')]
    assert hashlib.sha256(index.read_bytes()).hexdigest() == prior[str(index)]
    old, new = [(root/'source'/VM).read_text() for root in (opts.parent, opts.candidate)]
    extract = runpy.run_path(str(REPO/'scripts/check-ios26-packed-vm378.py'))['function']
    methods = ['find', 'findAt', 'peekWords', 'sampleWord', 'auditRange']
    returns = {'find': 'ZornGen7DirectVm26::Mapping *', 'findAt': 'const ZornGen7DirectVm26::Mapping *'}
    current = [extract(new, returns.get(method, 'IOReturn ')+'ZornGen7DirectVm26::'+method+'(')
               for method in methods]
    legacy = []
    for method in methods[2:]:
        name = 'ZornGen7DirectVm26::' + method
        code = extract(old, 'IOReturn '+name+'(')
        scan = '    for(size_t i=0;i<objects_;++i) {'
        assert code.count(scan) == 1
        legacy.append(code.replace(name, name+'Linear').replace(scan, scan+'\n        ++linearVisits;'))
    (out/'methods.inc').write_text('\n'.join(current+legacy)+'\n')
    code = index.read_text()
    probe = '            if(!cells_[i].key)return UINT32_MAX;'
    assert code.count(probe) == 1
    (out/'index.h').write_text(code.replace(probe, '            ++indexProbes;\n'+probe))
    (out/'IOKit').mkdir()
    (out/'IOKit/IOLib.h').write_text('''#include <new>
#define IONewData(T, n) new (std::nothrow) T[n]
#define IODeleteData(p, T, n) delete[] p
''')
    exe = out/'fixture'
    command = ['xcrun','clang++','-std=c++17','-O1','-g','-Wall','-Wextra','-Werror',
               '-fsanitize=address,undefined','-fno-sanitize-recover=all',
               '-I',str(out),str(HERE/'check.cpp'),'-o',str(exe)]
    subprocess.run(command, check=True)
    result = subprocess.check_output([str(exe)], text=True)
    print(result.strip())
    (out/'result.json').write_text(json.dumps(dict(passed=True, command=command, output=result.splitlines(),
        object_slots=4096, exact_compiled_methods=methods, physical_screen_fps=None), indent=2)+'\n')


if __name__ == '__main__':
    main()
