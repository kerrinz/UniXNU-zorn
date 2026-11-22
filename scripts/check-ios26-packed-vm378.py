#!/usr/bin/env python3
"""Measure slot visits in the native VM loops and exercise their record placement."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess


def function(source, signature):
    start = source.index(signature)
    end = source.index('{', start) + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end]


FIXTURE = r'''
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>

using IOReturn = int;
constexpr int kIOReturnSuccess=0, kIOReturnNotReady=1, kIOReturnBadArgument=2, kIOReturnIOError=3;
constexpr unsigned ZornSmmuSparse4KWrite=2;
constexpr int ZornSmmuSparse4KIoError=4,ZornSmmuSparse4KStateMismatch=5;
constexpr int ZornFailureVmCache261=0,ZornFailureBackend261=0,ZornFailureCache261=0;
constexpr size_t ZornGen7DirectVm26MaxObjects=4096;
static unsigned zorn_direct_coherent_skips[4];
static void zorn_failure_note261(unsigned,unsigned,unsigned,unsigned,unsigned,unsigned){}
static bool coherentMapping(unsigned writeback,unsigned shareability){return writeback && shareability;}

struct NativeAdrenoMemory {
    bool external=true;
    unsigned publications=0, readbacks=0, reassertions=0;
    bool retained=false, failPublication=false;
    unsigned spanCount() const{return 1;}
    size_t bytes() const{return 4096;}
    bool imported()const{return external;}
    void quarantine(){retained=true;}
    int publishForDevice(size_t,size_t,bool,bool){++publications;return failPublication;}
    int acquireDeviceWrites(size_t,size_t){++readbacks;return 0;}
    int reassertWriteCombined(uint32_t *){++reassertions;return 0;}
};
struct Surface { unsigned drops=0; uint32_t completed=0; };
static void zorn_surface_drop246(void *p){++static_cast<Surface *>(p)->drops;}
static void zorn_surface_completed246(void *p,uint32_t fence){static_cast<Surface *>(p)->completed=fence;}

class ZornGen7DirectVm26 {
public:
    struct Mapping {
        NativeAdrenoMemory *memory=nullptr;
        uint64_t handle=0,iova=0;
        size_t spans=0,mapped_spans=0;
        unsigned permissions=0,writeback=0,shareability=0,jobs=0;
        void *surface246=nullptr;
    };
    struct Records {
        Mapping slots[ZornGen7DirectVm26MaxObjects];
        mutable unsigned visits=0;
        explicit operator bool() const {return true;}
        Mapping &operator[](size_t at){assert(at<ZornGen7DirectVm26MaxObjects);++visits;return slots[at];}
        const Mapping &operator[](size_t at)const{assert(at<ZornGen7DirectVm26MaxObjects);++visits;return slots[at];}
    } mappings_;
    size_t objects_=0;
    bool attached_=true,poisoned_=false,distrust_write_combined_=false;
    struct {bool complete=false;} result_;
    IOReturn fail(unsigned){
        poisoned_=true;
        APPLY_QUARANTINE
        return kIOReturnIOError;
    }
    Mapping *find(uint64_t);
    IOReturn publishMapped();
    IOReturn acquireImported();
    IOReturn reassertWriteCombined(uint32_t *) const;
    IOReturn describe(uint64_t,uint64_t *,size_t *,unsigned *) const;
    void noteSurfaceCompletion246(uint32_t);
    IOReturn placement(NativeAdrenoMemory *memory,uint64_t handle,uint64_t iova,
                       unsigned permissions,unsigned writeback, unsigned shareability,Surface *surface) {
        ACTUAL_PLACE
        record->handle=handle;
        record->mapped_spans=record->spans;
        record->surface246=surface;
        return 0;
    }
    IOReturn retire(uint64_t handle) {
        Mapping *record=find(handle);
        assert(record && !record->jobs);
        ACTUAL_REMOVE
    }
};

ACTUAL_SCANS

int main()
{
    ZornGen7DirectVm26 vm;
    NativeAdrenoMemory memories[4];
    Surface surfaces[4];
    for(unsigned i=0;i<3;++i)
        assert(!vm.placement(&memories[i],i+1,4096*(i+1),i==0 ? 1 : 3,i==1,i==1,&surfaces[i]));
    vm.mappings_.visits=0;
    assert(!vm.publishMapped());
    std::printf("live=%zu visited=%u capacity=%zu\n",vm.objects_,vm.mappings_.visits,ZornGen7DirectVm26MaxObjects);
    std::fflush(stdout);
    assert(vm.mappings_.visits==3);
    assert(memories[0].publications==1 && !memories[1].publications && memories[2].publications==1);
    assert(!vm.acquireImported());
    assert(!memories[0].readbacks && !memories[1].readbacks && memories[2].readbacks==1);
    uint32_t reset=0;
    assert(!vm.reassertWriteCombined(&reset));
    for(unsigned i=0;i<3;++i)assert(memories[i].reassertions==1);
    vm.noteSurfaceCompletion246(8);
    assert(!surfaces[0].completed && surfaces[1].completed==8 && surfaces[2].completed==8);
    assert(!vm.retire(2) && vm.objects_==2 && surfaces[1].drops==1 && !surfaces[2].drops);
    uint64_t address=0;size_t bytes=0;unsigned permissions=0;
    assert(!vm.describe(3,&address,&bytes,&permissions) && address==12288 && bytes==4096 && permissions==3);
    assert(vm.describe(2,&address,&bytes,&permissions)==kIOReturnBadArgument);
    assert(vm.mappings_.slots[1].handle==3 && !vm.mappings_.slots[2].memory);
    assert(!vm.placement(&memories[3],4,16384,3,0,0,&surfaces[3]));
    assert(vm.mappings_.slots[2].handle==4);
    assert(!vm.retire(3) && !vm.retire(4) && !vm.retire(1) && !vm.objects_);
    vm.mappings_.visits=0;
    assert(!vm.publishMapped() && !vm.acquireImported() && !vm.mappings_.visits);
    for(auto &surface:surfaces)assert(surface.drops==1);

    assert(!vm.placement(&memories[0],5,4096,1,0,0,nullptr));
    assert(!vm.placement(&memories[3],0,16384,3,0,0,nullptr)); // in-progress map before handle publication
    memories[0].failPublication=true;
    assert(vm.publishMapped()==kIOReturnIOError && vm.poisoned_);
    assert(memories[0].retained && memories[3].retained && vm.objects_==2);
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--sanitizer', choices=('address,undefined', 'thread'), required=True)
    args = parser.parse_args()
    args.out.mkdir()
    vm = args.source / 'direct-runtime/ZornGen7DirectVm26.cpp'
    code = vm.read_text()
    maps = function(code, 'IOReturn ZornGen7DirectVm26::map(')
    unmaps = function(code, 'IOReturn ZornGen7DirectVm26::unmap(')
    placement = maps[maps.index('    Mapping *record'):maps.index('    if(coherentMapping(writeback')]
    if 'keeps the live records packed' in maps:
        placement = maps[maps.index('    // The serialized VM owner'):maps.index('    if(coherentMapping(writeback')]
    before_remove = unmaps.index('    if(record->surface246)')
    assert unmaps.index('retireAfterQuiescence()') < before_remove
    removal = unmaps[before_remove:unmaps.rindex('}')]
    fail = function(code, 'IOReturn ZornGen7DirectVm26::fail(')
    quarantine = next(line for line in fail.splitlines() if 'mappings_' in line)
    scans = '\n'.join(function(code, signature) for signature in (
        'ZornGen7DirectVm26::Mapping *ZornGen7DirectVm26::find(',
        'IOReturn ZornGen7DirectVm26::publishMapped(', 'IOReturn ZornGen7DirectVm26::acquireImported(',
        'IOReturn ZornGen7DirectVm26::describe(', 'IOReturn ZornGen7DirectVm26::reassertWriteCombined(',
        'void ZornGen7DirectVm26::noteSurfaceCompletion246('))
    fixture = args.out / 'fixture.cpp'
    fixture.write_text(FIXTURE.replace('ACTUAL_PLACE', placement).replace('ACTUAL_REMOVE', removal)
                       .replace('APPLY_QUARANTINE', quarantine).replace('ACTUAL_SCANS', scans))
    binary = args.out / 'fixture'
    compile_command = ['xcrun', 'clang++', '-std=c++17', '-g', '-fsanitize=' + args.sanitizer,
                       str(fixture), '-o', str(binary)]
    env = os.environ | dict(ASAN_OPTIONS='symbolize=0', UBSAN_OPTIONS='symbolize=0:halt_on_error=1',
                            TSAN_OPTIONS='symbolize=0:halt_on_error=1')
    runs = []
    for command in (compile_command, [str(binary)]):
        result = subprocess.run(command, text=True, capture_output=True, env=env, timeout=120)
        runs.append(dict(command=command, exit=result.returncode, stdout=result.stdout, stderr=result.stderr))
        (args.out / 'commands.json').write_text(json.dumps(runs, indent=2) + '\n')
        if result.returncode:
            raise SystemExit(result.stderr or result.returncode)
    paths = (vm, Path(__file__))
    result = dict(passed=True, sanitizer=args.sanitizer, observed=runs[-1]['stdout'].strip(),
                  sources={str(p.resolve()): hashlib.sha256(p.read_bytes()).hexdigest() for p in paths},
                  phone_access=False, hardware_qualified=False)
    (args.out / 'result.json').write_text(json.dumps(result, indent=2) + '\n')
    print(result['observed'])


if __name__ == '__main__':
    main()
