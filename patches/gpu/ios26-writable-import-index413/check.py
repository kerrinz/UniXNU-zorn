#!/usr/bin/env python3
"""Compare completion walks and exercise exact packed-slot index updates."""

import argparse
import json
from pathlib import Path
import runpy
import subprocess


HERE = Path(__file__).resolve().parent
REPO = HERE.parents[2]
UNIT = 'direct-runtime/ZornGen7DirectVm26'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('baseline', type=Path)
    parser.add_argument('candidate', type=Path)
    args = parser.parse_args()
    out = args.candidate/'host-tests/writable-import'
    out.mkdir(parents=True)
    old, new = [(root/'source'/(UNIT+'.cpp')).read_text() for root in (args.baseline,args.candidate)]
    extract = runpy.run_path(str(REPO/'scripts/check-ios26-packed-vm378.py'))['function']
    header = (args.candidate/'source'/(UNIT+'.h')).read_text()
    member, = [row for row in header.splitlines() if 'uint64_t writable_imports_' in row]
    (out/'member.inc').write_text(member+'\n')
    methods = [extract(new, signature) for signature in (
        'void ZornGen7DirectVm26::setWritableImport(', 'size_t ZornGen7DirectVm26::nextWritableImport(',
        'IOReturn ZornGen7DirectVm26::acquireImported(', 'void ZornGen7DirectVm26::noteSurfaceCompletion246(')]
    methods[1] = methods[1].replace('    while (first < objects_) {','    while (first < objects_) {\n        ++wordReads;')
    for method, signature, anchor in (
        ('oldAcquire','IOReturn ZornGen7DirectVm26::acquireImported(', 'for(size_t i=0;i<objects_;++i) {'),
        ('oldCompletion','void ZornGen7DirectVm26::noteSurfaceCompletion246(',
         'for(size_t i=0;mappings_ && i<objects_;++i){'),
    ):
        text = extract(old,signature)
        assert text.count(anchor)==1
        name = signature.split('::')[1].rstrip('(')
        methods.append(text.replace('::'+name,'::'+method,1).replace(anchor,anchor+'\n        ++oldVisits;'))
    mapping = extract(new,'IOReturn ZornGen7DirectVm26::map(')
    start = mapping.index('    record->handle = next_handle_++')
    end = mapping.index('    *handle = record->handle;',start)
    assert mapping.index('status=streams_->releaseAfterTableUpdate') < start
    methods.append('void ZornGen7DirectVm26::publish(Mapping mapping)\n{\n'
                   '    auto *record = &mappings_[objects_++]; *record=mapping;\n'+mapping[start:end]+'}')
    unmap = extract(new,'IOReturn ZornGen7DirectVm26::unmap(')
    start = unmap.index('    handle_index_.erase(handle);')
    end = unmap.index('    result_.complete=true;',start)
    assert unmap.index('if(record->memory->retireAfterQuiescence()') < start
    assert unmap.index('if(record->surface246)zorn_surface_drop246') < start
    methods.append('void ZornGen7DirectVm26::erase(size_t slot)\n{\n'
                   '    auto *record = &mappings_[slot]; const uint64_t handle = record->handle;\n'
                   +unmap[start:end]+'}')
    reset, = [line for line in extract(new,'void ZornGen7DirectVm26::freeMetadata(').splitlines()
              if 'memset(writable_imports_' in line]
    methods.append('void ZornGen7DirectVm26::reset()\n{\n    objects_=0;\n'+reset+'\n}')
    (out/'methods.inc').write_text('\n'.join(methods)+'\n')
    executable = out/'fixture'
    command = ['xcrun','clang++','-std=c++17','-O2','-g','-Wall','-Wextra','-Werror',
               '-fsanitize=address,undefined','-fno-sanitize-recover=all',
               '-I',str(out),str(HERE/'check.cpp'),'-o',str(executable)]
    subprocess.run(command,check=True)
    stdout = subprocess.check_output([executable],text=True)
    print(stdout.strip())
    (out/'result.json').write_text(json.dumps(dict(passed=True, command=command,stdout=stdout.splitlines(),
        max_slots=4096, randomized_updates=8192, physical_screen_fps=None),indent=2)+'\n')


if __name__ == '__main__':
    main()
