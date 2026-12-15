// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornBenchScan26.h"
#include <cassert>
#include <initializer_list>
struct Surface {
    struct Info {
        uint32_t pixelFormat=0x42475241u, bytesPerElement=4, planeCount=0, elementWidth=1,
                 elementHeight=1, width=1125, height=2436, bytesPerRow=4544;
    } info;
    bool kbase=true, kpixels=true, tiled=false;
    Surface *shared() { assert(kbase); return this; }
};
int main()
{
    using B = ZornBenchScan26;
    Surface s;
    int32_t src[]={0,0,1125,2436}, dst[]={0,0,1125,2436};
    auto check = [&]{return B::layout(&s, false, src, dst, 1125, 2436);};
    assert(check()==B::Full);
    assert(B::layout(&s, true, src, dst, 1125, 2436)==B::Layers);
    assert(B::layout<Surface>(nullptr, false, src, dst, 1125, 2436)==B::Layers);
    dst[2]=dst[3]=0;
    assert(check()==B::DefaultRect);
    src[0]=1;
    assert(check()==B::Region);
    src[0]=0; dst[3]=-1;
    assert(check()==B::Region);
    dst[3]=0; s.tiled=true;
    assert(check()==B::Tiled);
    s.kbase=false;
    assert(check()==B::UnknownLayout);
    s={};s.info.width=1126;
    assert(check()==B::Size);
    for (auto stride : {4496u,4501u,65536u}) {
        s={};s.info.bytesPerRow=stride;
        assert(check()==B::Size);
    }
    s={};s.info.pixelFormat=0;
    assert(check()==B::Format);
}
