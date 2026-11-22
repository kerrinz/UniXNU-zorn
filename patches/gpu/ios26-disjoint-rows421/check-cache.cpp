// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include "HoujiPresent26.h"

constexpr size_t PAGE_SIZE = 16384;
constexpr size_t Line = 64;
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
    uintptr_t devicePage = 0;
    std::vector<uintptr_t> lines;
    unsigned attributes = 0, barriers = 0;
};
static CacheTrace trace;
struct HoujiCache26 {
    unsigned attribute(uintptr_t address) {
        ++trace.attributes;
        return (address & ~(PAGE_SIZE - 1)) == trace.devicePage ? 0 : 0xff;
    }
    void cleanInvalidate(uintptr_t address) { trace.lines.push_back(address); }
    void barrier() { ++trace.barriers; }
};
static bool houji26SurfaceStorage(const MiniIOSurface &s, uintptr_t &base, size_t &capacity) {
    base = s.base;
    capacity = s.capacity;
    return true;
}
#define __builtin_arm_rsr64(register_name) (4ULL << 16)
#include "cache.inc"

int main()
{
    MiniIOSurface image, other;
    MiniIOSurface *surfaces[SWAP_LAYERS]{&image,&image,&image,&other};
    std::array<uint8_t,SWAP_SOURCE(SWAP_LAYERS)> swap{};
    auto rect=[&](unsigned layer, int y, int height) {
        const int32_t words[]{2,y,1100,height};
        memcpy(swap.data()+SWAP_SOURCE(layer),words,sizeof(words));
    };
    // Shuffled order. Rows 117..147 and 147..167 are adjacent.
    rect(0,2100,21);
    rect(1,147,20);
    rect(2,117,30);
    rect(3,9,10);
    const auto plan=zorn26SourceRows421(&image,swap.data(),surfaces,false);
    assert(plan.count==2);
    assert(plan.ranges[0].first==117 && plan.ranges[0].end==167 && plan.ranges[0].layers==6);
    assert(plan.ranges[1].first==2100 && plan.ranges[1].end==2121 && plan.ranges[1].layers==1);
    assert(houji26AcquireSurface(&image,117,2121));
    const auto oldLines=trace.lines.size();
    trace={};
    assert(zorn26AcquireRows421(&image,plan));
    assert(trace.barriers==2);
    assert(trace.lines.size()==71*Stride/Line);
    assert(trace.lines[49*Stride/Line]==Base+166*Stride);
    assert(trace.lines[50*Stride/Line]==Base+2100*Stride);
    assert(trace.lines.back()==Base+2121*Stride-Line);
    const auto newLines=trace.lines.size();

    trace={};
    trace.devicePage=(Base+2100*Stride)&~(PAGE_SIZE-1);
    assert(!zorn26AcquireRows421(&image,plan) && trace.attributes>1 && trace.lines.empty() && !trace.barriers);

    rect(1,130,28);
    const auto overlapping=zorn26SourceRows421(&image,swap.data(),surfaces,false);
    assert(overlapping.count==2 && overlapping.ranges[0].first==117 &&
           overlapping.ranges[0].end==158 && overlapping.ranges[0].layers==6);

    const auto recorder=zorn26SourceRows421(&image,swap.data(),surfaces,true);
    assert(recorder.count==1 && recorder.ranges[0].first==0 && recorder.ranges[0].end==Height &&
           recorder.ranges[0].layers==7);
    assert(zorn26SourceRows421(&other,swap.data(),surfaces,true).ranges[0].first==9);
    rect(2,0,0);
    const auto defaulted=zorn26SourceRows421(&image,swap.data(),surfaces,false);
    assert(defaulted.count==1 && defaulted.ranges[0].first==0 && defaulted.ranges[0].end==Height);
    rect(2,INT32_MAX,INT32_MAX);
    const auto malformed=zorn26SourceRows421(&image,swap.data(),surfaces,false);
    assert(malformed.count==1 && malformed.ranges[0].end==Height);
    image.capacity--;
    trace={};
    assert(!zorn26AcquireRows421(&image,plan) && trace.attributes==0 && trace.lines.empty());
    printf("{\"cache_line_bytes\":64,\"legacy_lines\":%zu,\"candidate_lines\":%zu}\n",oldLines,newLines);
}
