// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>
#include "ZornPanelSampling383.h"
#include "ZornGen7Present26.h"
#include "ZornScaledStageTrace408.h"

static constexpr unsigned PanelWidth=1440, PanelHeight=3200;
static constexpr unsigned SWAP_LAYERS=4, SWAP_SIZE=0x108;
constexpr unsigned SWAP_SURFACE(unsigned i) { return 0x54 + i * 4; }
constexpr unsigned SWAP_SOURCE(unsigned i) { return 0x64 + i * 16; }

static uint32_t swapWord(const uint8_t *swap, unsigned offset)
{
    uint32_t value;
    memcpy(&value, swap + offset, sizeof(value));
    return value;
}

struct minisurf_result {
    uint32_t width, height, bytesPerRow, bytesPerElement=4, planeCount=0;
    uint32_t elementWidth=1, elementHeight=1, offset=16, allocSize;
};
struct Memory {
    uint8_t *data;
    size_t size;
    uint8_t *getBytesNoCopy() const { return data; }
    uintptr_t getVirtualAddress() const { return uintptr_t(data); }
    size_t getLength() const { return size; }
};
struct MiniIOSurface {
    uint32_t sid;
    minisurf_result info;
    Memory *memory, *client=nullptr, *clientMap=nullptr;
    uint8_t *kpixels;
    const uint8_t *pixels() const { return kpixels + info.offset; }
};
#include "snapshot.inc"
#include "baseline.inc"

static bool leaseHeld=false;
static unsigned released=0;
extern "C" int zorn_gen7_present_begin_frame26(uint32_t) { assert(!leaseHeld); leaseHeld=true; return 2; }
extern "C" void zorn_gen7_present_end26() { assert(leaseHeld); leaseHeld=false; ++released; }
static uint64_t mach_absolute_time() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
static uint64_t zornDisplayUptimeUs348(uint64_t duration) { return duration/1000; }

struct StageOwner {
    uint8_t *fZornScaledStage407=nullptr, *fRecBase=nullptr;
    bool fRecDone=false, live=true, expired=false;
    uint32_t fWidth=1125, fHeight=2436, fPanelWidth=PanelWidth, fPanelHeight=PanelHeight;
    ZornScaledStageTrace408::Summary fZornScaledStageTrace408;
    bool deferLiveSwap(uint64_t) const { return expired; }
    bool run(const uint8_t *swap, MiniIOSurface **surfaces, ZornGen7PresentLease26 *gpuReadLease,
             ZornStagedLayer420 (&output)[SWAP_LAYERS]) {
        const auto retryAfterRestore = [] { return false; };
#include "stage.inc"
        std::copy(stagedSources,stagedSources + SWAP_LAYERS,output);
        assert(stagedFrame == bool(output[0].pixels || output[1].pixels || output[2].pixels || output[3].pixels));
        return true;
    }
};

struct RowJob;
struct IOMobileFramebuffer {
    uint32_t fPanelHeight=PanelHeight, fRowBytes=PanelWidth*4;
    uint32_t fColumn[PanelWidth]{};
    uint16_t fColumnWeight[PanelWidth]{};
    bool fDiff=false;
    unsigned fDiffPixels=0, fDiffLeft=~0u, fDiffRight=0, fDiffTop=~0u, fDiffBottom=0;
    __attribute__((noinline)) void drawRowsImpl(const RowJob *, int32_t, int32_t, uint32_t *);
};
#include "rows.inc"

struct Source {
    std::vector<uint32_t> buffer;
    Memory memory;
    MiniIOSurface surface;
    Source(uint32_t id, uint32_t w, uint32_t h, uint32_t pitch)
        : buffer(size_t(pitch)*h + 4), memory{reinterpret_cast<uint8_t *>(buffer.data()),buffer.size()*4},
          surface{id,{w,h,pitch*4,4,0,1,1,16,uint32_t(memory.size)},&memory,nullptr,nullptr,memory.data} {
        for(size_t i=0;i<buffer.size();++i) buffer[i]=0xff000000 | ((i*154621u + id*2551u)&0xffffff);
    }
};

using Rectangle = std::array<int32_t,4>;

static void render(std::vector<uint32_t> &output, MiniIOSurface *s, const Rectangle &crop,
                   const Rectangle &dest, const ZornStagedLayer420 &stage, bool filter)
{
    int32_t sx=crop[0], sy=crop[1], sw=crop[2], sh=crop[3];
    if (sw <= 0 || sh <= 0) {
        sx=sy=0;
        sw=s->info.width;
        sh=s->info.height;
    }
    const int32_t px0=dest[0], py0=dest[1], px1=px0+dest[2], py1=py0+dest[3];
    const int32_t cx0=std::max(0,px0), cx1=std::min(int32_t(PanelWidth),px1);
    const int32_t cy0=std::max(0,py0), cy1=std::min(int32_t(PanelHeight),py1);
    const auto *sourceOverride = stage.pixels;
    const auto sourceFirstRow = stage.firstRow;
    IOMobileFramebuffer fb;
    ZornPanelSampling383::Cache column, row;
    std::array<int64_t,PanelHeight> offsets{};
    std::vector<uint32_t> scratch(size_t(sw)+PanelWidth);
    ZornPanelSampling383::columns(column, {px0,px1,cx0,cx1,sw,filter?0:sx,filter}, fb.fColumn, fb.fColumnWeight);
    ZornPanelSampling383::rows(row, {py0,py1,cy0,cy1,sh,0,filter}, offsets.data());
    RowJob job{};
    uint8_t *target = reinterpret_cast<uint8_t *>(output.data());
#include "source-selection.inc"
    job.sw = sw; job.sh = sh;
    job.px0 = px0; job.px1 = px1; job.py0 = py0; job.py1 = py1;
    job.cx0 = cx0; job.cx1 = cx1; job.visibleRowFirst = cy0; job.visibleRowEnd = cy1;
    job.filter = filter; job.rowOffsets = offsets.data(); job.repeatRowOffset = sw;
    job.unscaled = dest[2] == sw && dest[3] == sh && px0 >= 0 && px1 <= int32_t(PanelWidth);
    fb.drawRowsImpl(&job,cy0,cy1,scratch.data());
}

int main(int argc, char **)
{
    Source primary(7,1125,2436,1152), badge(19,61,87,63);
    const Rectangle crops[]={{9,117,1100,200},{3,12,55,61},{0,2100,120,21}, {}};
    const Rectangle dests[]={{-8,0,1448,710},{1132,190,55,61},{810,120,500,100}, {}};
    std::array<uint8_t,SWAP_SIZE> swap{};
    MiniIOSurface *surfaces[SWAP_LAYERS]{&primary.surface,&badge.surface,&primary.surface,nullptr};
    for (unsigned i=0; i<3; ++i) {
        memcpy(swap.data()+SWAP_SURFACE(i),&surfaces[i]->sid,4);
        memcpy(swap.data()+SWAP_SOURCE(i),crops[i].data(),sizeof(crops[i]));
    }
    std::vector<uint64_t> scratch(ZornScaledStageBytes407/8, UINT64_C(0x1122334455667788));
    auto *stage=reinterpret_cast<uint8_t *>(scratch.data());
    const auto primaryBytes=221*primary.surface.info.bytesPerRow;
    const auto badgeBytes=61*badge.surface.info.bytesPerRow;
    const auto needed=primaryBytes+badgeBytes;
    ZornStagedLayer420 output[SWAP_LAYERS]{};

    auto refuse = [&](size_t capacity) {
        assert(!zorn26StageScaledLayers420(stage,capacity,swap.data(),surfaces,output));
        for (auto result:output) assert(!result.pixels && !result.firstRow);
        assert(std::all_of(scratch.begin(),scratch.end(),[](uint64_t word){return word==UINT64_C(0x1122334455667788);}));
    };
    refuse(needed-1);
    --badge.surface.info.allocSize; refuse(needed); ++badge.surface.info.allocSize;
    badge.surface.client=&badge.memory; refuse(needed); badge.surface.client=nullptr;
    swap[SWAP_SURFACE(1)]=20; refuse(needed); swap[SWAP_SURFACE(1)]=19;
    surfaces[1]=nullptr; refuse(needed); surfaces[1]=&badge.surface;
    size_t offset=badge.surface.info.offset;
    badge.surface.info.offset=4;
    badge.surface.info.bytesPerRow+=2; refuse(needed);
    badge.surface.info.bytesPerRow-=2;
    badge.surface.info.offset=uint32_t(offset);

    // Move the odd-strided source first and prove the next snapshot is
    // naturally aligned without copying the four padding bytes.
    std::swap(surfaces[0],surfaces[1]);
    memmove(swap.data()+SWAP_SOURCE(0),crops[1].data(),sizeof(crops[1]));
    memmove(swap.data()+SWAP_SOURCE(1),crops[0].data(),sizeof(crops[0]));
    swap[SWAP_SURFACE(0)]=19; swap[SWAP_SURFACE(1)]=7;
    refuse(needed);
    assert(zorn26StageScaledLayers420(stage,needed+4,swap.data(),surfaces,output)==needed);
    assert(output[0].pixels==stage && output[1].pixels==stage+badgeBytes+4 && output[2].pixels==output[1].pixels+200*primary.surface.info.bytesPerRow);
    assert(scratch[badgeBytes/8]>>32 == 0x11223344);
    std::swap(surfaces[0],surfaces[1]);
    memcpy(swap.data()+SWAP_SOURCE(0),crops[0].data(),sizeof(crops[0]));
    memcpy(swap.data()+SWAP_SOURCE(1),crops[1].data(),sizeof(crops[1]));
    swap[SWAP_SURFACE(0)]=7; swap[SWAP_SURFACE(1)]=19;

    StageOwner owner;
    owner.fZornScaledStage407=stage;
    owner.fRecBase=stage;
    {
        ZornGen7PresentLease26 lease(1);
        assert(owner.run(swap.data(),surfaces,&lease,output) && leaseHeld && !output[0].pixels);
    }
    owner.fRecBase=nullptr;
    {
        owner.expired=true;
        ZornGen7PresentLease26 lease(1);
        assert(!owner.run(swap.data(),surfaces,&lease,output) && !leaseHeld);
        owner.expired=false;
    }

    const auto savedPrimary=primary.buffer, savedBadge=badge.buffer;
    std::vector<uint32_t> expected(size_t(PanelWidth)*PanelHeight), actual(expected.size());
    auto draw = [&](std::vector<uint32_t> &target, const ZornStagedLayer420 (&layers)[SWAP_LAYERS], bool filter) {
        for(unsigned i=0;i<3;++i) render(target,surfaces[i],crops[i],dests[i],layers[i],filter);
    };
    for (bool filter : {false,true}) {
        const ZornStagedLayer420 direct[SWAP_LAYERS]{};
        draw(expected,direct,filter);
        ZornGen7PresentLease26 lease(1);
        const auto before=released;
        assert(owner.run(swap.data(),surfaces,&lease,output) && !leaseHeld && released==before+1);
        assert(output[0].firstRow==117 && output[1].firstRow==12 && output[2].firstRow==2100 &&
               output[2].pixels==output[0].pixels+200*primary.surface.info.bytesPerRow);
        assert(owner.fZornScaledStageTrace408.bytes == size_t(filter?3:2)*needed);
        std::thread writer([&]{
            std::fill(primary.buffer.begin(),primary.buffer.end(),0x34aa22bcu);
            std::fill(badge.buffer.begin(),badge.buffer.end(),0xfedcba98u);
        });
        draw(actual,output,filter);
        writer.join();
        assert(expected==actual);
        std::copy(savedPrimary.begin(),savedPrimary.end(),primary.buffer.begin());
        std::copy(savedBadge.begin(),savedBadge.end(),badge.buffer.begin());
    }
    // Default crops still use the complete retained surface and can share a
    // frame with a smaller overlay when capacity permits.
    const Rectangle full{};
    memcpy(swap.data()+SWAP_SOURCE(0),full.data(),sizeof(full));
    assert(zorn26StageScaledLayers420(stage,ZornScaledStageBytes407,swap.data(),surfaces,output)
           == size_t(primary.surface.info.height)*primary.surface.info.bytesPerRow + badgeBytes);
    assert(!output[0].firstRow && output[0].pixels==output[2].pixels);

    memcpy(swap.data()+SWAP_SOURCE(0),crops[0].data(),sizeof(crops[0]));
    const size_t baselineBytes = 2004*primary.surface.info.bytesPerRow + badgeBytes;
    ZornStagedLayer420 legacy[SWAP_LAYERS]{};
    assert(!baselineLayerStage(stage,needed,swap.data(),surfaces,legacy));
    assert(zorn26StageScaledLayers420(stage,needed,swap.data(),surfaces,output)==needed);
    assert(baselineLayerStage(stage,ZornScaledStageBytes407,swap.data(),surfaces,legacy)==baselineBytes);
    if (argc==1) {
        // Measure only the snapshot copy, separately from cache maintenance
        // or the concurrent drawing workload.
        std::vector<uint64_t> before, after;
        auto measure=[&](auto stageFrame, ZornStagedLayer420 (&layer)[SWAP_LAYERS], size_t bytes) {
            const auto start=mach_absolute_time();
            assert(stageFrame(stage,ZornScaledStageBytes407,swap.data(),surfaces,layer)==bytes);
            return mach_absolute_time()-start;
        };
        for (unsigned i=0;i<60;++i) {
            if (i%2) {
                before.push_back(measure(baselineLayerStage,legacy,baselineBytes));
                after.push_back(measure(zorn26StageScaledLayers420,output,needed));
            } else {
                after.push_back(measure(zorn26StageScaledLayers420,output,needed));
                before.push_back(measure(baselineLayerStage,legacy,baselineBytes));
            }
        }
        std::sort(before.begin(),before.end());
        std::sort(after.begin(),after.end());
        printf("snapshot_bytes=%zu->%zu host_copy_us=%.3f->%.3f\n",
               baselineBytes,size_t(needed),before[before.size()/2]/1000.0,after[after.size()/2]/1000.0);
    }
    puts("PASS layered/cropped pixels, shared source, bounded capacity, recorder and expiry, concurrent mutation");
}
