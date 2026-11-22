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

static constexpr unsigned Width=1125, Height=2436, Pitch=1152;
static constexpr unsigned PanelWidth=1440, PanelHeight=3200;
static constexpr unsigned SWAP_LAYERS=4, SWAP_SIZE=0x108;
constexpr unsigned SWAP_SURFACE(unsigned layer){return 0x54 + layer * 4;}
constexpr unsigned SWAP_SOURCE(unsigned layer){return 0x64 + layer * 16;}
constexpr unsigned SWAP_DEST(unsigned layer){return 0xc4 + layer * 16;}
constexpr unsigned SWAP_ID=0;
static uint32_t swapWord(const uint8_t *swap,unsigned offset) {
    uint32_t word=0;
    memcpy(&word,swap+offset,sizeof(word));
    return word;
}
struct minisurf_result {
    uint32_t width=Width,height=Height,bytesPerRow=Pitch*4,bytesPerElement=4,planeCount=0;
    uint32_t elementWidth=1,elementHeight=1,offset=16,allocSize=Pitch*4*Height+16;
};
struct Memory {
    uint8_t *data;
    size_t size;
    void *getBytesNoCopy() const {return data;}
    uintptr_t getVirtualAddress() const {return uintptr_t(data);}
    size_t getLength() const {return size;}
};
struct MiniIOSurface {
    uint32_t sid=7;
    minisurf_result info;
    Memory *memory=nullptr,*client=nullptr,*clientMap=nullptr;
    uint8_t *kpixels=nullptr;
};
#include "source.inc"

static bool leaseHeld=false;
static unsigned releaseCount=0;
extern "C" int zorn_gen7_present_begin_frame26(uint32_t) {assert(!leaseHeld);leaseHeld=true;return 2;}
extern "C" void zorn_gen7_present_end26() {assert(leaseHeld);leaseHeld=false;++releaseCount;}
static uint64_t mach_absolute_time() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
static uint64_t zornDisplayUptimeUs348(uint64_t when) {return when/1000;}
template<class... Args> static void IOLog(Args...) {}

struct StageOwner {
    uint8_t *fZornScaledStage407=nullptr,*fRecBase=nullptr;
    bool fRecDone=false,fZornScaledStageReported407=false,live=true,expired=false;
    uint32_t fWidth=Width,fHeight=Height,fPanelWidth=PanelWidth,fPanelHeight=PanelHeight;
    bool deferLiveSwap(uint64_t) const {return expired;}
    bool begin(const uint8_t *swap, MiniIOSurface **surfaces, ZornGen7PresentLease26 *gpuReadLease,
               const uint8_t *&result) {
        const auto retryAfterRestore=[] {return false;};
        #include "stage.inc"
        result=stagedSource;
        return true;
    }
};

struct RowJob;
struct IOMobileFramebuffer {
    uint32_t fPanelHeight=PanelHeight,fRowBytes=PanelWidth*4;
    uint32_t fColumn[PanelWidth]{};
    uint16_t fColumnWeight[PanelWidth]{};
    bool fDiff=false;
    unsigned fDiffPixels=0,fDiffLeft=~0u,fDiffRight=0,fDiffTop=~0u,fDiffBottom=0;
    __attribute__((noinline)) void drawRowsImpl(const RowJob *, int32_t, int32_t, uint32_t *);
};
#include "rows.inc"

int main(int argc,char **)
{
    constexpr auto count=size_t(Pitch)*Height;
    std::vector<uint32_t> data(count+4), saved(count+4);
    auto *raw=reinterpret_cast<uint8_t *>(data.data());
    for(size_t i=0;i<data.size();++i) data[i]=0xff000000 | (i * 154621u & 0xffffff);
    saved=data;
    Memory memory{raw,data.size()*sizeof(uint32_t)};
    MiniIOSurface surface;
    surface.memory=&memory;
    surface.kpixels=raw;
    MiniIOSurface *surfaces[SWAP_LAYERS]{&surface};
    std::array<uint8_t,SWAP_SIZE> swap{};
    std::memcpy(swap.data()+SWAP_SURFACE(0),&surface.sid,4);
    std::vector<uint32_t> scratch(ZornScaledStageBytes407/4), blendRow(Width+PanelWidth);
    StageOwner owner;
    owner.fZornScaledStage407=reinterpret_cast<uint8_t *>(scratch.data());
    const auto *pixels=raw+surface.info.offset;
    const auto checkFallback=[&] {
        const uint8_t *staged=nullptr;
        ZornGen7PresentLease26 lease(1);
        assert(owner.begin(swap.data(),surfaces,&lease,staged));
        assert(!staged && leaseHeld);
    };
    owner.fRecBase=raw;checkFallback();owner.fRecBase=nullptr;
    owner.live=false;checkFallback();owner.live=true;
    owner.fPanelWidth=Width;owner.fPanelHeight=Height;checkFallback();owner.fPanelWidth=PanelWidth;owner.fPanelHeight=PanelHeight;
    surfaces[1]=&surface;checkFallback();surfaces[1]=nullptr;
    swap[SWAP_SURFACE(2)]=1;checkFallback();swap[SWAP_SURFACE(2)]=0;
    swap[SWAP_SURFACE(0)]=9;checkFallback();swap[SWAP_SURFACE(0)]=7;
    uint8_t *temp=owner.fZornScaledStage407;owner.fZornScaledStage407=nullptr;checkFallback();owner.fZornScaledStage407=temp;
    const int32_t crop[]={1,0,int32_t(Width)-1,int32_t(Height)};
    memcpy(swap.data()+SWAP_SOURCE(0),crop,sizeof(crop));checkFallback();
    std::fill_n(swap.data()+SWAP_SOURCE(0),sizeof(crop),0);
    memcpy(swap.data()+SWAP_DEST(0),crop,sizeof(crop));checkFallback();
    std::fill_n(swap.data()+SWAP_DEST(0),sizeof(crop),0);
    surface.client=&memory;checkFallback();surface.client=nullptr;
    --surface.info.allocSize;checkFallback();++surface.info.allocSize;
    assert(!zorn26StageScaledSource407(temp,count*4-1,swap.data(),surfaces,Width,Height));
    {
        owner.expired=true;
        ZornGen7PresentLease26 lease(1);
        const uint8_t *stage=nullptr;
        const unsigned before=releaseCount;
        assert(!owner.begin(swap.data(),surfaces,&lease,stage) && !leaseHeld && releaseCount==before+1);
        owner.expired=false;
    }

    std::vector<uint32_t> direct(PanelWidth*PanelHeight), result(direct.size());
    IOMobileFramebuffer framebuffer;
    ZornPanelSampling383::Cache x,y;
    std::vector<int64_t> rows(PanelHeight);
    ZornPanelSampling383::columns(x,{0,PanelWidth,0,PanelWidth,Width,0,true},framebuffer.fColumn,framebuffer.fColumnWeight);
    ZornPanelSampling383::rows(y,{0,PanelHeight,0,PanelHeight,Height,0,true},rows.data());
    auto draw=[&](const uint8_t *source,std::vector<uint32_t> &destination){
        const RowJob job{source,reinterpret_cast<uint8_t *>(destination.data()),Pitch*4,0,0,Width,Height,
            0,0,PanelWidth,PanelHeight,0,PanelWidth,0,PanelHeight,true,false,false,rows.data(),Width};
        framebuffer.drawRowsImpl(&job,0,PanelHeight,blendRow.data());
    };
    draw(pixels,direct);
    {
        ZornGen7PresentLease26 lease(1);
        const uint8_t *staged=nullptr;
        const unsigned before=releaseCount;
        assert(owner.begin(swap.data(),surfaces,&lease,staged) && staged && !leaseHeld && releaseCount==before+1);
        // A successor can modify its original IOSurface while the renderer
        // is reading the private, reconstructed input.
        std::thread successor([&] {std::fill(data.begin()+4,data.end(),0x12abc234);});
        draw(staged,result);
        successor.join();
        assert(result==direct && releaseCount==before+1);
        std::memcpy(data.data(),saved.data(),saved.size()*sizeof(uint32_t));
    }
    std::vector<uint64_t> baselineNs, snapshotNs, totalNs;
    const unsigned trials=argc>1 ? 1 : 21;
    for(unsigned i=0;i<trials;++i){
        uint64_t directTime=0, held=0, total=0;
        auto control=[&] {
            ZornGen7PresentLease26 lease(1);
            const auto start=mach_absolute_time();
            draw(pixels,direct);
            directTime=mach_absolute_time()-start;
        };
        auto candidate=[&] {
            ZornGen7PresentLease26 lease(1);
            const auto start=mach_absolute_time();
            const uint8_t *staged=nullptr;
            assert(owner.begin(swap.data(),surfaces,&lease,staged) && staged && !leaseHeld);
            held=mach_absolute_time()-start;
            draw(staged,result);
            total=mach_absolute_time()-start;
        };
        if(i%2){control();candidate();}else{candidate();control();}
        assert(result==direct);
        if(trials==1||i>=3){baselineNs.push_back(directTime);snapshotNs.push_back(held);totalNs.push_back(total);}
    }
    auto median=[](auto &v){std::sort(v.begin(),v.end());return v[v.size()/2]/1e6;};
    std::printf("%.4f %.4f %.4f\n",median(baselineNs),median(snapshotNs),median(totalNs));
}
