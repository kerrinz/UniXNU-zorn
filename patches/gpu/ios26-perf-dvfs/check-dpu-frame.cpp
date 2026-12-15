// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornDpuFrame26.h"
#include <cassert>
#include <cstdio>
#include <vector>

struct TestSurface {
    bool kbase=true, kpixels=true, memory=true, client=false, tiled=false;
    struct {
        uint32_t pixelFormat=0x42475241u, bytesPerElement=4, planeCount=0, elementWidth=1,
                 elementHeight=1, prohibitUseCount=0, protectionOptions=0, width=1125,
                 height=2436, bytesPerRow=4544, offset=16, allocSize=16+2436*4544;
    } info;
    TestSurface *shared() { return this; }
};

int main()
{
    using namespace ZornDpuFrame26;
    TestSurface s;
    int32_t src[]={0,0,1125,2436}, dst[]={0,0,1125,2436};
    auto ok = [&]{return eligible(&s,src,dst,1125,2436);};
    assert(ok());
    for (auto &x : src) { ++x; assert(!ok()); --x; }
    for (auto &x : dst) { --x; assert(!ok()); ++x; }
    dst[2]=dst[3]=0; assert(!ok()); dst[2]=1125; dst[3]=2436;
    s.client=true; assert(!ok());
    s={}; s.info.offset=UINT32_MAX-3; assert(!ok());
    s={}; --s.info.allocSize; assert(!ok());
    s={}; s.info.prohibitUseCount=1; assert(!ok());
    s={}; s.info.protectionOptions=1; assert(!ok());
    s={}; s.info.pixelFormat=0; assert(!ok());
    s={}; s.tiled=true; assert(!ok());
    s={}; s.kpixels=false; assert(!ok());
    for (uint32_t stride : {4544u,5760u}) {
        std::vector<uint32_t> p(stride/4*2436,0xff000000u);
        const auto bytes = p.size()*4;
        auto points = [&]{ return lit(p.data(),stride,1125,2436,bytes); };
        assert(points()==0);
        for (unsigned y=0; y<2436; ++y)
            for (unsigned x=1125; x<stride/4; ++x) p[y*(stride/4)+x]=1;
        assert(points()==0);
        p[(2436/16)*(stride/4)+1125/16]=1;
        assert(points()==1);
        for (auto &v:p) v=0xff;
        assert(points()==64);
        assert(lit(p.data(),stride,1125,2436,bytes-1)==-1);
        assert(lit(p.data(),stride-1,1125,2436,bytes)==-1);
        assert(lit(nullptr,stride,1125,2436,bytes)==-1);
    }
    std::puts("PASS strict direct layouts, allocation bounds and lit-point stride");
}
