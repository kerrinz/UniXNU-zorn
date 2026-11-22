// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include "HoujiPresent26.h"

static size_t pageSize = 16384;
static unsigned ctrShift = 4;
constexpr uintptr_t Base = 0x400000;
constexpr uint32_t Width = 1125, Height = 2436, Stride = 4608;
struct minisurf_result {
    uint32_t width, height, bytesPerRow, allocSize, offset;
    unsigned bytesPerElement, planeCount, elementWidth, elementHeight;
};
struct MiniIOSurface {
    minisurf_result info{Width, Height, Stride, Stride * Height, 0, 4, 0, 1, 1};
    uintptr_t base = Base, kpixels = Base;
    size_t capacity = Stride * Height;
};
struct CacheTrace {
    uintptr_t devicePage = 0, nonCacheablePage = 0;
    bool allNonCacheable = false;
    std::vector<uintptr_t> lines;
    unsigned attributes = 0, barriers = 0;
};
static CacheTrace trace;
struct HoujiCache26 {
    unsigned attribute(uintptr_t address) {
        ++trace.attributes;
        const uintptr_t page = address & ~(pageSize - 1);
        if (page == trace.devicePage) return 0;
        return trace.allNonCacheable || page == trace.nonCacheablePage ? 0x44 : 0xff;
    }
    void cleanInvalidate(uintptr_t address) { trace.lines.push_back(address); }
    void barrier() { ++trace.barriers; }
};
static bool houji26SurfaceStorage(const MiniIOSurface &s, uintptr_t &base, size_t &capacity) {
    base = s.base;
    capacity = s.capacity;
    return true;
}
#define PAGE_SIZE pageSize
#define __builtin_arm_rsr64(register_name) (uint64_t(ctrShift) << 16)
namespace before {
#include "before.inc"
}
namespace after {
#include "after.inc"
}

int main()
{
    MiniIOSurface source, other;
    MiniIOSurface *surfaces[SWAP_LAYERS]{&source,&source,&source,&other};
    std::array<uint8_t,SWAP_SOURCE(SWAP_LAYERS)> swap{};
    auto rect = [&](unsigned layer, int y, int height, int width) {
        const int32_t words[]{0,y,width,height};
        memcpy(swap.data()+SWAP_SOURCE(layer),words,sizeof(words));
    };
    auto control = [&](bool recording = false) {
        return before::zorn26AcquireRows421(&source,before::zorn26SourceRows421(&source,swap.data(),surfaces,recording));
    };
    auto candidate = [&](bool recording = false) {
        return after::zorn26AcquireRows421(&source,after::zorn26SourceRows421(&source,swap.data(),surfaces,recording));
    };
    rect(0,2100,21,1100);
    rect(1,147,20,1100);
    rect(2,117,30,1100);
    const uintptr_t nonCacheable = (Base+120*Stride)&~(pageSize-1);
    trace.nonCacheablePage = nonCacheable;
    assert(control());
    const auto legacy = trace;
    trace={};
    trace.nonCacheablePage = nonCacheable;
    assert(candidate());
    assert(trace.attributes * 2 == legacy.attributes && legacy.barriers==2 && trace.barriers==1);
    assert(trace.lines==legacy.lines);
    const auto batched = trace;

    trace={};
    trace.devicePage = (Base+2100*Stride)&~(pageSize-1);
    assert(!candidate() && trace.attributes>1 && trace.lines.empty() && !trace.barriers);
    trace={};
    source.capacity--;
    assert(!candidate() && trace.attributes==0 && trace.lines.empty());
    ++source.capacity;
    ctrShift=0;
    assert(!candidate() && trace.attributes==0);
    ctrShift=4;
    pageSize=0;
    assert(!candidate() && trace.attributes==0);
    pageSize=16384;

    // Three separate source ranges in one page. Two round to the same
    // cache line. The third keeps a real gap in the maintenance ranges.
    source.info={1,200,4,832,0,4,0,1,1};
    source.capacity=832;
    rect(0,2,1,1);
    rect(1,8,1,1);
    rect(2,100,1,1);
    trace={};
    assert(control());
    const auto sharedLegacy=trace;
    trace={};
    assert(candidate());
    assert(trace.attributes==2 && trace.barriers==1);
    assert((trace.lines==std::vector<uintptr_t>{Base,Base+384}));
    assert((sharedLegacy.lines==std::vector<uintptr_t>{Base,Base,Base+384}));
    const auto sharedNew=trace;

    trace={};
    assert(candidate(true));
    assert(trace.barriers==1 && trace.lines.size()==13);

    // A full allowed byte count may round outward at the first and last
    // cache lines. The single-range path still admits the original size.
    constexpr unsigned maxBytes=256*1024*1024;
    source.info={1024,maxBytes/4096,4096,maxBytes+4,4,4,0,1,1};
    source.capacity=maxBytes+64;
    trace={};
    trace.allNonCacheable=true;
    assert(control(true) && trace.lines.empty() && trace.barriers==1);
    const auto maxQueries=trace.attributes;
    trace={};
    trace.allNonCacheable=true;
    assert(candidate(true) && trace.lines.empty() && trace.barriers==1 && trace.attributes==maxQueries);
    printf("{\"disjoint_page_queries\":[%u,%u],\"disjoint_barriers\":[%u,%u],"
           "\"separate_regions_same_page_queries\":[%u,%u],\"shared_line_operations\":[%zu,%zu]}\n",
           legacy.attributes,batched.attributes,legacy.barriers,batched.barriers,
           sharedLegacy.attributes,sharedNew.attributes,sharedLegacy.lines.size(),sharedNew.lines.size());
}
