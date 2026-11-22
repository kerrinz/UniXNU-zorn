#!/usr/bin/env python3
"""Replay packed VM ownership controls with the exact linked client index."""

import argparse
import hashlib
import json
import os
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
    parser.add_argument('index', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    previous = REPO/'scripts/check-ios26-packed-vm378.py'
    helpers = runpy.run_path(str(previous))
    get = helpers['function']
    base = (args.parent/VM).read_text()
    code = (args.candidate/VM).read_text()
    maps = get(code, 'IOReturn ZornGen7DirectVm26::map(')
    unmaps = get(code, 'IOReturn ZornGen7DirectVm26::unmap(')
    place = maps[maps.index('    // The serialized VM owner'):maps.index('    if(coherentMapping(writeback')]
    publish = maps[maps.index('    record->handle = next_handle_++'):maps.index('    result_.complete = true;')]
    assert maps.index('releaseAfterTableUpdate') < maps.index(publish)
    retired = unmaps.index('    if(record->surface246)')
    assert unmaps.index('releaseAfterTableUpdate') < unmaps.index('retireAfterQuiescence()') < retired
    remove = unmaps[retired:unmaps.rindex('}')]
    fail = get(code, 'IOReturn ZornGen7DirectVm26::fail(')
    quarantine = next(line for line in fail.splitlines() if 'mappings_' in line)
    scans = '\n'.join(get(code, signature) for signature in (
        'ZornGen7DirectVm26::Mapping *ZornGen7DirectVm26::find(',
        'IOReturn ZornGen7DirectVm26::publishMapped(', 'IOReturn ZornGen7DirectVm26::acquireImported(',
        'IOReturn ZornGen7DirectVm26::describe(', 'IOReturn ZornGen7DirectVm26::reassertWriteCombined(',
        'void ZornGen7DirectVm26::noteSurfaceCompletion246('))
    original_find = get(base, 'ZornGen7DirectVm26::Mapping *ZornGen7DirectVm26::find(')
    original_find = original_find.replace('::find(', '::findLinear(').replace('handle)\n','handle) const\n')
    index = args.index.read_text()
    marker = '            if(!cells_[i].key)return UINT32_MAX;'
    assert index.count(marker) == 1
    (output/'index.h').write_text(index.replace(marker,'            ++indexProbes;\n'+marker))
    (output/'IOKit').mkdir()
    (output/'IOKit/IOLib.h').write_text('''#include <cassert>
#include <new>
inline bool failAllocation=false;
#define IONewData(T, n) (failAllocation ? nullptr : new (std::nothrow) T[n])
#define IODeleteData(p, T, n) delete[] p
''')
    fixture = helpers['FIXTURE']
    fixture = '#include <cstddef>\nstatic std::size_t indexProbes=0;\n#include "index.h"\n' + fixture
    replacements = {
        '    } mappings_;': '        operator Mapping *() {return slots;}\n    } mappings_;',
        '        Mapping slots[ZornGen7DirectVm26MaxObjects];': '        mutable Mapping slots[ZornGen7DirectVm26MaxObjects];',
        '        const Mapping &operator[](size_t at)const': '        Mapping &operator[](size_t at)const',
        '    Mapping *find(uint64_t);': '''    NativeAdrenoHandleIndex<ZornGen7DirectVm26MaxObjects> handle_index_;
    uint64_t next_handle_=1;
    Mapping *find(uint64_t) const;
    Mapping *findLinear(uint64_t) const;
    ~ZornGen7DirectVm26(){handle_index_.release();}''',
        '        record->handle=handle;\n        record->mapped_spans=record->spans;\n        record->surface246=surface;': '''        record->mapped_spans=record->spans;
        record->surface246=surface;
        if (handle) {
            next_handle_=handle;
            uint64_t returned=0;
            uint64_t *handle=&returned;
            ACTUAL_PUBLISH
            assert(returned==record->handle);
        }''',
        '    ZornGen7DirectVm26 vm;': '''    ZornGen7DirectVm26 vm;
    failAllocation=true;
    assert(!vm.handle_index_.allocate() && !vm.find(1));
    failAllocation=false;
    assert(vm.handle_index_.allocate());''',
        'ACTUAL_PLACE': place,
        'ACTUAL_PUBLISH': publish,
        'ACTUAL_REMOVE': remove,
        'APPLY_QUARANTINE': quarantine,
        'ACTUAL_SCANS': scans+'\n'+original_find,
        'int main()': '''void exerciseCapacity();
int main()''',
        '    assert(memories[0].retained && memories[3].retained && vm.objects_==2);': '''    assert(memories[0].retained && memories[3].retained && vm.objects_==2);
    exerciseCapacity();''',
    }
    for old, new in replacements.items():
        assert fixture.count(old) == 1, old
        fixture = fixture.replace(old,new)
    source = output/'fixture.cpp'
    source.write_text(fixture+'\n'+(HERE/'capacity.inc').read_text())
    target = output/'fixture'
    command = ['xcrun','clang++','-std=c++17','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
               '-fno-sanitize-recover=all','-I',str(output),str(source),'-o',str(target)]
    subprocess.run(command,check=True)
    result = subprocess.check_output([str(target)],text=True,env=os.environ|{'ASAN_OPTIONS':'symbolize=0'})
    digest = lambda path: hashlib.sha256(path.read_bytes()).hexdigest()
    record = dict(passed=True, output=result.splitlines(), command=command,
                  sources={str(p):digest(p) for p in (args.parent/VM,args.candidate/VM,args.index,previous,Path(__file__),HERE/'capacity.inc')})
    (output/'result.json').write_text(json.dumps(record,indent=2,sort_keys=True)+'\n')
    print(result.strip())


if __name__ == '__main__':
    main()
