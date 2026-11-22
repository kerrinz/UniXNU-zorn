#!/usr/bin/env python3
"""Compare the exact preflight paths and the linked range accounting."""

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
    args = parser.parse_args()
    old, new = [(root/'source'/VM).read_text() for root in (args.parent,args.candidate)]
    extract = runpy.run_path(str(REPO/'scripts/check-ios26-packed-vm378.py'))['function']
    out = args.candidate/'host-tests/alias-count'
    out.mkdir(parents=True)
    receipt = json.loads((args.candidate/'verified-offline.json').read_text())
    link = json.loads(Path(receipt['link_receipt']).read_text())
    vm, = [Path(obj) for obj in link['link_objects'] if obj.endswith('-ZornGen7DirectVm26.cpo')]
    deps = vm.with_suffix('.d').read_text().split()
    header, = [Path(token) for token in deps if token.endswith('/ZornGen7DirectVm26Alias.h')]
    methods = [extract(new, entry) for entry in ('static bool overlap(', 'static unsigned aliasClass(unsigned',
               'static unsigned aliasClass(const ZornSmmuSparse4KRange')]
    for name, source in (('previous',old),('current',new)):
        source = extract(source, 'IOReturn ZornGen7DirectVm26::preflight(')
        region = source[source.index('    const unsigned mine='):]
        if name == 'previous':
            count = '    for(size_t i=0;i<spanCount();++i)\n        if(aliasClass('
            assert region.count(count) == 1
            region = region.replace(count, '    for(size_t i=0;i<spanCount();++i)\n        if((++countScans, aliasClass(')
            region = region.replace(')!=mine)++other;', ')!=mine))++other;', 1)
        methods.append(f'IOReturn ZornGen7DirectVm26::{name}(const Memory *memory, const Arena *a, '
                       'unsigned permissions, unsigned writeback, unsigned shareability) const\n{\n'+region)

    seed = extract(new, 'IOReturn ZornGen7DirectVm26::attachSeeded(')
    line, = [line for line in seed.splitlines() if '++alias_class_spans_' in line]
    assert seed.index('ZornSmmuSparse4KLiveAudit(') < seed.index(line)
    reset, = [line for line in extract(new, 'void ZornGen7DirectVm26::freeMetadata(').splitlines()
              if 'memset(alias_class_spans_' in line]
    mapped = extract(new, 'IOReturn ZornGen7DirectVm26::map(')
    add, = [line for line in mapped.splitlines() if 'alias_class_spans_[' in line]
    unmapped = extract(new, 'IOReturn ZornGen7DirectVm26::unmap(')
    begin, = [line for line in unmapped.splitlines() if 'auto &class_spans =' in line]
    reduce, = [line for line in unmapped.splitlines() if 'class_spans -= spans;' in line]
    for text, change in ((mapped, add), (unmapped, reduce)):
        assert text.index('status=streams_->releaseAfterTableUpdate') < text.index('if(status)return fail(status);',
                    text.index('status=streams_->releaseAfterTableUpdate')) < text.index(change)
    assert unmapped.index('if (class_spans < spans)') < unmapped.index('status=streams_->haltForTableUpdate')
    methods += [
        'void ZornGen7DirectVm26::rebuildSeeds()\n{\n'+line+'\n}',
        'void ZornGen7DirectVm26::reset()\n{\n'+reset+'\n    count = 0;\n}',
        'void ZornGen7DirectVm26::commitMap(size_t spans,unsigned permissions,unsigned writeback,unsigned shareability)'
        '\n{\n'+add+'\n}',
        'bool ZornGen7DirectVm26::commitUnmap(size_t spans,unsigned permissions,unsigned writeback,unsigned shareability)'
        '\n{\n'+begin.replace('record->','')+'\n    if (class_spans < spans) return false;\n'+reduce+'\n    return true;\n}',
    ]
    (out/'methods.inc').write_text('\n'.join(methods)+'\n')
    executable = out/'fixture'
    cmd = ['xcrun','clang++','-std=c++17','-O2','-g','-Wall','-Wextra','-Werror',
           '-fsanitize=address,undefined','-fno-sanitize-recover=all','-I',str(out),'-I',str(header.parent),
           str(HERE/'check.cpp'),'-o',str(executable)]
    subprocess.run(cmd, check=True)
    stdout = subprocess.check_output([str(executable)], text=True)
    print(stdout.strip())
    (out/'result.json').write_text(json.dumps(dict(passed=True, command=cmd, stdout=stdout.splitlines(),
        physical_index_header=dict(path=str(header),sha256=hashlib.sha256(header.read_bytes()).hexdigest()),
        scenario_count=32768, max_spans=262144, physical_screen_fps=None),indent=2)+'\n')


if __name__ == '__main__':
    main()
