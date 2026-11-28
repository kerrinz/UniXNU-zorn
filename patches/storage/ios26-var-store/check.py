#!/usr/bin/env python3
"""Exercise the K80 UFS gate and the adapted archive slot selection."""
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
source = Path(sys.argv[1]).read_text()
selection = source[source.index("static int pass(const struct head"):source.index("static int\nsave(void)")]
fixture = r'''
#include "ZornVarStore26.h"
#include <cassert>
#include <cstring>
#include <cstddef>
#define BLOCK 4096
#define SLOTS 2
struct head { int slot; uint64_t generation; };
static bool valid[] = {true, true}, readable = true, payload[] = {true, true};
static head slots[] = {{0, 8}, {1, 9}};
static unsigned char bytes[SLOTS][BLOCK];

int slot_at(int slot) { return slot; }
int device_read(int slot, void *out, size_t size) {
    if (!readable) return 0;
    memcpy(out, bytes[slot], size);
    return 1;
}
int read_head(int slot, head *out) {
    if (!valid[slot]) return 0;
    *out = slots[slot];
    return 1;
}
int newest(head *out) {
    int best = -1;
    for (int slot=0;slot<SLOTS;++slot) {
        head h;
        if (read_head(slot,&h) && (best<0 || h.generation>out->generation)) {
            *out=h;
            best=slot;
        }
    }
    return best;
}
'''
post = r'''
static int pass(const head *h, int make) { assert(!make); return payload[h->slot]; }
int main() {
    head chosen{};
    assert(newest_complete(&chosen)==1 && chosen.generation==9);
    payload[1]=false;
    assert(newest_complete(&chosen)==0 && chosen.generation==8);
    // A torn header also leaves the last complete generation selected.
    valid[1]=false;
    assert(newest_complete(&chosen)==0 && 1-chosen.slot==1);
    valid[0]=false;
    bytes[1][9]=1;
    assert(newest_complete(&chosen)<0 && !blank_store());
    bytes[1][9]=0;
    assert(blank_store());
    readable=false;
    assert(!blank_store());

    using namespace ZornVarStore26;
    constexpr uint32_t first=47271680+First, last=first+Blocks-1;
    uint8_t command[32]={1,0x20};
    command[14]=0x10;
    command[16]=0x2a;command[17]=8;command[24]=1;
    auto lba=[&](uint32_t lba) {
        for(int i=0;i<4;++i) command[18+i]=static_cast<uint8_t>(lba>>(24-8*i));
    };
    auto allowed=[&]() { return permitsWrite(command,sizeof(command),1,4096,first,16,true); };
    lba(first); assert(allowed());
    assert(!permitsWrite(command,sizeof(command),1,4096,first,16,false));
    lba(last); assert(allowed());
    lba(last+1); assert(!allowed());
    lba(first-1); assert(!allowed());
    lba(first); command[17]=0; assert(!allowed());
    command[17]=8;command[2]=1;assert(!allowed());
    command[2]=0;command[3]=1;assert(!allowed());
    command[3]=0;command[31]=1;assert(!allowed());
}
'''
with tempfile.TemporaryDirectory() as temporary:
    directory = Path(temporary)
    code = directory / "check.cpp"
    code.write_text(fixture + selection + post)
    binary = directory / "check"
    subprocess.run(["clang++", "-std=c++17", "-fsanitize=address,undefined", "-I", str(HERE),
                    str(code), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
print("PASS: interrupted generation, corrupt payload, nonempty refusal and FUA write bounds")
