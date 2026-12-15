// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornDpuRestore26.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
using namespace ZornDpuRestore26;
static constexpr unsigned page=16384, w=1125, h=2436, stride=5760, pitch=4544, back=0xfd800000;
static constexpr ZornDpuLatch26::Target shown{0x10000010,pitch};
struct Surface {
    uint8_t *kbase, *kpixels;
    bool client=false, tiled=false;
    unsigned sid=17;
    struct Memory { uint64_t length; uint64_t getLength() { return length; } } *memory;
    struct {
        uint32_t pixelFormat=0x42475241, bytesPerElement=4, planeCount=0, elementWidth=1,
                 elementHeight=1, prohibitUseCount=0, protectionOptions=0, width=w, height=h,
                 bytesPerRow=pitch, offset=16, allocSize=16+h*pitch;
    } info{};
    Surface *shared() { return this; }
};
struct Port {
    unsigned reads=0, fail=0;
    bool sample(ZornDpuLatch26::Sample &s) {
        s={++reads, shown.address, shown.address, pitch, pitch, false, false};
        if (fail==1) s.pending=true;
        if (fail==2) ++s.source1;
        if (fail==3) s.fault=true;
        if (fail==4 && reads==2) ++s.stride0;
        return fail!=5;
    }
};
int main()
{
    constexpr unsigned len=(16+h*pitch+4095)&~4095u;
    std::vector<uint8_t> mem(page+len);
    Surface::Memory desc{mem.size()};
    Surface s{mem.data(),mem.data()+page,false,false,17,&desc};
    struct { Surface *surface; Surface::Memory *mem; unsigned sid,mapStart,mapBytes,iova; }
        slot{&s,&desc,17,page,len,shown.address-16};
    auto valid=[&]{return bound(slot,&s,shown,w,h,page,32u<<20);};
    assert(valid());
    ++slot.iova; assert(!valid()); --slot.iova;
    --slot.mapBytes; assert(!valid()); ++slot.mapBytes;
    --desc.length; assert(!valid()); ++desc.length;
    ++s.sid; assert(!valid()); --s.sid;
    ++s.info.offset; assert(!valid()); --s.info.offset;
    ++s.kpixels; assert(!valid()); --s.kpixels;
    alignas(page) static uint32_t fb[h][stride/4];
    auto *src=s.kpixels+16;
    for (unsigned y=0; y<h; ++y) for (unsigned x=0; x<w; ++x)
        reinterpret_cast<uint32_t *>(src+y*pitch)[x]=y*w+x+1;
    for (unsigned fail=0; fail<=7; ++fail) {
        memset(fb,0xcc,sizeof(fb));
        Port port{0,fail};
        unsigned rows=0, barriers=0;
        auto translate=[&](uintptr_t va) {
            const auto off=va-uintptr_t(fb);
            return back+off+((fail==6 && off==page) || (fail==7 && off==sizeof(fb)-1));
        };
        auto copy=[&](const uint8_t *in,uint32_t *out,unsigned count) {
            assert(out==fb[rows] && count==w && in==src+rows*pitch && !barriers);
            memcpy(out,in,4*w); ++rows;
        };
        const bool ok=restore(port,shown,src,reinterpret_cast<uint8_t *>(fb),back,stride,w,h,page,
                              translate,copy,[&] { assert(rows==h); ++barriers; });
        assert(ok==(fail==0));
        if (fail && fail!=4) { assert(!rows && !barriers); continue; }
        assert(rows==h && barriers==1 && port.reads==2);
        if (ok) fb[11][9]=0;
        for (unsigned y=0; y<h; ++y) for (unsigned x=0; x<stride/4; ++x)
            assert(fb[y][x]==(x>=w ? 0xccccccccu : (ok && y==11 && x==9) ? 0 : y*w+x+1));
    }
    puts("PASS direct fallback, one-pixel damage, odd width, padding, stale slots and changed route");
}
