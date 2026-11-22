#!/usr/bin/env python3
"""Run the exact direct-ring command setup against the linked PM4 encoder."""
import argparse
import hashlib
import json
from pathlib import Path
import runpy
import subprocess


HERE = Path(__file__).resolve().parent
FILE = 'direct-runtime/ZornGen7DirectSubmit26.cpp'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('parent', type=Path)
    parser.add_argument('source', type=Path)
    parser.add_argument('out', type=Path)
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir(parents=True)
    extract = runpy.run_path(str(HERE.parents[2]/'scripts/check-ios26-retirement-chain.py'))['extract']
    pm4, = [Path(line) for line in (args.parent/'link.filelist').read_text().splitlines()
            if line.endswith('/AdrenoPM4.o')]
    encoder, = [Path(word) for word in pm4.with_suffix('.d').read_text().split()
                if word.endswith('/AdrenoPM4.c')]
    source = {}
    for label, root in [('before', args.parent/'source'), ('after', args.source)]:
        path = root/FILE
        source[label] = dict(path=str(path.resolve()), sha256=hashlib.sha256(path.read_bytes()).hexdigest())
        text = path.read_text()
        setup = extract(text, 'IOReturn ZornGen7DirectSubmit26::submit(')
        first = setup.index('    /* Every buffer is validated')
        end = setup.index('    IOReturn swept=retireCompleted();')
        setup = setup[first:end]
        loop = 'if(handles[j]==buffer.handle)' if label == 'before' else 'if (handles[j] == buffer.handle)'
        assert setup.count(loop) == 1
        setup = setup.replace(loop, 'if (handleMatches(handles[j], buffer.handle))')
        assert setup.count('AdrenoPM4Type7(') == 1
        (out/f'{label}.inc').write_text(setup.replace('AdrenoPM4Type7(', 'encodeIb('))
    compiler = ['xcrun','clang++','-std=c++17','-Wall','-Wextra','-Werror','-O2']
    report = {'sources':source, 'encoder':dict(path=str(encoder), sha256=hashlib.sha256(encoder.read_bytes()).hexdigest())}
    for name, flags in [('benchmark', []), ('sanitizers', ['-DINSTRUMENT=1',
                         '-fsanitize=address,undefined','-fno-sanitize-recover=all'])]:
        obj, exe = out/f'{name}.pm4.o', out/name
        encode = ['xcrun','clang','-std=c11','-O2',*flags,'-c',str(encoder),'-o',str(obj)]
        subprocess.run(encode, check=True)
        command = [*compiler,*flags,'-I'+str(out),'-I'+str(encoder.parent),str(HERE/'check.cpp'),
                   str(obj),'-o',str(exe)]
        subprocess.run(command, check=True)
        lines = subprocess.check_output([str(exe)],text=True,timeout=45).splitlines()
        report[name] = dict(encoder_command=encode, command=command, output=lines)
        print('\n'.join(lines))
    report.update(passed=True, commands_and_reference_order_equal=True, phone_access=False)
    (out/'result.json').write_text(json.dumps(report,indent=2)+'\n')


if __name__ == '__main__':
    main()
