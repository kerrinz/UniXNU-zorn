// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../drivers/ZornAudio/ZornMpssEther.h"
#include <cassert>
#include <cstring>
using namespace ZornMpss;
int main() {
    CellLease c={};
    assert(!c.setup(0,1,0,1,1400));
    assert(c.setup(0x0a000002,0x0a000001,0xfffffffc,0x0a000001,1400));
    assert(c.router==0x0a000003 && c.mask==0xfffffff8);
    assert(!c.setup(0x0a000000,0x0a000001,0xffffffff,0x08080808,1400));
    assert(!c.router);
    assert(c.setup(0x0a000001,0x0a000002,0xffffffff,0x0a000002,1400));
    assert(c.router==0x0a000003 && c.dns==0x0a000002);
    assert(c.setup(0x0a020307,0x0a020301,0xffffff00,0x08080808,1400));
    assert(c.router==0x0a020301 && c.mask==0xfffffff0);
    uint8_t f[342]={}, out[342]={};
    memcpy(f+6,c.host,6);
    c.put(f+12,0x800);
    f[14]=0x45; f[23]=17;
    c.put(f+16,328);
    c.word(f+30,UINT32_MAX);
    c.put(f+34,68); c.put(f+36,67); c.put(f+38,308);
    auto *b=f+42;
    b[0]=1;b[1]=1;b[2]=6;
    c.word(b+4,0x77665544);
    c.put(b+10,0x8000);
    memcpy(b+28,c.host,6);
    c.word(b+236,0x63825363);
    b[240]=53; b[241]=1; b[242]=1; b[243]=255;
    for(unsigned i=0;i<342;++i) assert(!c.answer(f,i,out));
    assert(c.answer(f,342,out)==342 && out[284]==2 && !c.sum(out+14));
    assert(c.u32(out+46)==0x77665544 && c.u16(out+52)==0x8000 && c.u32(out+58)==c.ip && c.u32(out+62)==c.router);
    assert(c.u32(out+305)==c.router && c.u32(out+311)==c.dns && c.u16(out+317)==1400);
    b[242]=3; b[243]=50; b[244]=4; c.word(b+245,c.ip); b[249]=255;
    assert(c.answer(f,342,out)==342 && out[284]==5 && c.u16(out+52)==0x8000 && c.u32(out+62)==c.router);
    ++b[248];
    assert(c.answer(f,342,out)==342 && out[284]==6 && !c.u32(out+58) && !c.u32(out+62));
    b[244]=90;
    assert(!c.answer(f,342,out));
    c.put(f+12,0x806); c.word(f+14,0x10800); c.word(f+18,0x06040001);
    memcpy(f+22,c.host,6);
    c.word(f+28,c.ip); c.word(f+38,c.ip);
    assert(!c.answer(f,42,out));
    c.word(f+38,c.router);
    assert(c.answer(f,42,out)==42 && c.u32(out+28)==c.router && out[21]==2);
}
