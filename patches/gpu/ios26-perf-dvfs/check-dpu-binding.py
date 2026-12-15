#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Run the actual DPU cold-binding block against fake descriptors and leaves."""
import subprocess
import tempfile
from pathlib import Path
d = Path(__file__).resolve().parent
h=(d/'ZornDpuSmmu26.h').read_text()
s=h[h.index('static void initOnce()'):h.index('static bool writeSlotPages(')]
assert s.index('gState.tables = tables;') < s.index('wr32(cb,')
assert s[s.index('wr32(cb,'):].count('gState.uncertain = true;') == 2
assert not any(v in s[s.index('wr32(cb,'):] for v in ['OSSafeReleaseNULL','IOFreeData'])
code='''
#include "ZornDpuPages26.h"
#include <cstddef>
#include <cassert>
#include <cstdio>
using IOByteCount=uint64_t;
using addr64_t=uint64_t;
constexpr unsigned kIOMemoryMapperNone=0, kIOReturnSuccess=0;
struct Descriptor {
    unsigned prepares=0, completes=0, retains=0;
    uint64_t pa=0x100000000ULL;
    bool fail=false;
    int prepare() { ++prepares;return fail; }
    void complete() {++completes;}
    void retain() {++retains;}
    uint64_t getPhysicalSegment(size_t offset,IOByteCount *length,unsigned) {
        *length=4096;
        return pa + offset;
    }
};
struct Surface { uint32_t sid=1, retains=0; void retain(){++retains;} };
using MiniIOSurface=Surface;
using IOMemoryDescriptor=Descriptor;
'''
code+=h[h.index('inline constexpr uint32_t kDpuWindow'):h.index('struct State {')]
code+='''
uint32_t zorn_dpu_zc_stats[8]{};
struct Test {
    SlotScratch *scratch;
    Descriptor *tables;
    uint64_t *l1;
    SlotEntry slots[kDpuSlots]{};
    uint64_t clock=1;
    bool uncertain=false,active=true;
} gState{};
unsigned calls=0;
bool fail=false;
bool writeSlotPages(unsigned slot,const uint64_t *pages,unsigned count){
    ++calls;
    assert(slot==1 && count==2 && gState.slots[slot].mem && gState.slots[slot].surface);
    assert(pages[0]==gState.slots[slot].mem->pa && pages[1]==pages[0]+4096);
    return !fail;
}
bool bind(Surface *surface, Descriptor *mem) {
    const size_t mapStart=0, mapBytes=8192;
    int pick=1;
    auto &ent=gState.slots[pick];
'''
code+=h[h.index('        if (mem->prepare()'):h.index('        hit = pick;')]
code+='''
    return true;
}
int main(){
    static SlotScratch scratch{};
    static uint64_t root[kTableBytes/8]{};
    Surface s;
    Descriptor table,mem;
    table.pa=0x88000000u;
    gState.scratch=&scratch;
    gState.tables=&table;
    gState.l1=root;
    auto &last=root[1024+kDpuSlots*kDpuSlotPages-1];
    last=kLeafAttrs | (mem.pa+4096);
    assert(!bind(&s,&mem) && !calls && !mem.retains && !s.retains && mem.completes==1);
    last=0;
    mem.pa=table.pa-4096;
    assert(!bind(&s,&mem) && !calls && mem.completes==2);
    mem.pa=kSplashStart-4096;
    assert(!bind(&s,&mem) && !calls && mem.completes==3);
    mem.pa=0x110000000ULL;
    mem.fail=true;
    assert(!bind(&s,&mem) && !calls && mem.completes==3);
    mem.fail=false;
    fail=true;
    assert(!bind(&s,&mem) && calls==1 && mem.completes==3 && s.retains==1 && mem.retains==1);
    assert(gState.uncertain && !gState.active && gState.slots[1].mem==&mem);
    gState=Test{&scratch,&table,root};
    Surface other;
    Descriptor clear;
    fail=false;
    assert(bind(&other,&clear) && calls==2 && clear.retains==1 && !clear.completes);
    assert(!gState.uncertain && gState.active && gState.slots[1].surface==&other);
    std::puts("PASS exact binding block rejects late, table and splash aliases before install, TLBSYNC failure pins");
}
'''

with tempfile.TemporaryDirectory() as tmp:
    output = Path(tmp) / 'binding'
    subprocess.run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-O2',
                    '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    '-I', str(d), '-x', 'c++', '-', '-o', str(output)],
                   input=code, text=True, check=True)
    subprocess.run([str(output)], check=True)
