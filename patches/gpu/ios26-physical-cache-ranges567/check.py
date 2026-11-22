"""Compare both cache walkers' ordered operations on fragmented CPU aperture mappings."""
import re
import subprocess
import sys
import tempfile
from pathlib import Path


def walker(path, name):
    source = Path(path).read_text()
    first = source.index('IOReturn NativeAdrenoMaintainPhysicalPages(')
    end = source.index('\n}', first) + 2
    code = source[first:end].replace('NativeAdrenoMaintainPhysicalPages', name)
    code = code.replace('__asm__ volatile("mrs %0, ctr_el0":"=r"(ctr))', 'ctr=4u<<16')
    code = code.replace('__asm__ volatile("dsb sy":::"memory")', 'events.push_back(4)')
    return re.sub(r'__asm__ volatile\("dc (\w+), %0"::"r"\(address\):"memory"\)',
                  lambda m: 'events.push_back(address+' + str(['cvac','civac','ivac'].index(m[1])) + ')', code)


with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    program = root / 'compare.cpp'
    program.write_text(r"""
#include <cassert>
#include <cstdint>
#include <cstddef>
#include <algorithm>
#include <vector>
using vm_size_t=size_t;
using vm_offset_t=uintptr_t;
using vm_map_address_t=uintptr_t;
using IOReturn=int;
enum NativeAdrenoCacheOperation {NativeAdrenoClean,NativeAdrenoCleanInvalidate,NativeAdrenoInvalidate};
enum {kIOReturnBadArgument=1,kIOReturnUnsupported=2,kIOReturnSuccess=0};
uint64_t gPhysBase=0x8000,gPhysSize, boundary, missing;
unsigned translations;
std::vector<uint64_t> events;
void disable_preemption(){events.push_back(5);}
void enable_preemption(){events.push_back(6);}
uint64_t mach_absolute_time(){return 0;}
void noteMaintenance(uint64_t,size_t bytes){events.push_back(bytes);}
vm_offset_t phystokv(uint64_t page) {
    ++translations;
    assert(page>=gPhysBase && page-gPhysBase<gPhysSize);
    return page==missing ? 0 : page+0x100000+(page/boundary%2)*0x200000;
}
vm_map_address_t phystokv_range(uint64_t page,vm_size_t *length) {
    *length=std::min<vm_size_t>(*length,boundary-page%boundary);
    if (missing>page) *length=std::min<vm_size_t>(*length,missing-page);
    return phystokv(page);
}
""" + walker(sys.argv[1], 'prior') + '\n' + walker(sys.argv[2], 'candidate') + r"""
int main() {
    unsigned fewer=0;
    for (auto span:{4096,16384,32768,262144})
    for (auto size:{4096,65536,500000})
    for (auto offset:{4096,32768,49152,524288})
    for (auto bytes:{4096,16384,262144,303104})
    for (auto failure:{0,65536})
    for (auto op:{NativeAdrenoClean,NativeAdrenoCleanInvalidate,NativeAdrenoInvalidate}) {
        boundary=span; gPhysSize=size; missing=failure;
        events.clear();translations=0;
        const auto status=prior(offset,bytes,op);
        const auto expected=events;const auto original=translations;
        events.clear();translations=0;
        assert(candidate(offset,bytes,op)==status && events==expected);
        assert(translations<=original);
        fewer+=translations<original;
    }
    assert(fewer);
}
""")
    binary = root / 'compare'
    subprocess.run(['clang++', '-std=c++17', '-O2', '-fsanitize=address,undefined',
                    str(program), '-o', str(binary)], check=True)
    subprocess.run([binary], check=True)
