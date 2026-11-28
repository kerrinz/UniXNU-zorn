/* SPDX-License-Identifier: GPL-2.0-only */
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <vector>

// Inspect native request sums in this single host translation unit.
#define private public
#define protected public
#define __builtin_arm_rsr64(reg) 0u
#include "ZornGen7NativeIccAggregate.cpp"
#undef __builtin_arm_rsr64
#undef protected
#undef private
#include "ZornGen7IccHlosSource26.inc"
namespace Source = ZornGen7IccHlosSource26;
using namespace ZornGen7Icc;
using IOReturn=int;
enum {kIOReturnSuccess, kIOReturnNotReady, kIOReturnExclusiveAccess, kIOReturnNotOpen};
enum class IccApplyAssessment {SourceReturned, Unknown};
struct Result { IccApplyAssessment assessment; bool source_return_available; int source_return; };

struct Storage {
    IORecursiveLock gate{};
    IORecursiveLock *domainGate=&gate;
    bool synced=true, recommitReady=true;
    NativeDomain domain{domainGate,&synced};
    struct {bool forwardAllowed()const{return true;}} rsc;
    struct {size_t binding_count=Source::gpu_startup_bcm_count;} transport;
    enum class VideoPhase {Empty,Prepared,Held,Retained};
    VideoPhase videoPhase=VideoPhase::Empty;
    NativeRequest *videoRequests[3][Source::max_video_path]{};
    uint32_t floor=0;
    size_t noBcms=0;
    unsigned writes=0, failAt=0;
    struct Owner {
        Storage &s;NativePath path;
        Owner(Storage &s,NativeRequest **r,size_t n):s(s),path(s.domain,r,n,n){}
        Result setActualBandwidth(uint32_t avg,uint32_t peak){
            assert(!IORecursiveLockHaveLock(s.domainGate));
            BandwidthChange change(path,avg,peak);
            assert(change.stageActualRequests().assessment==
                   AggregateAssessment::ActualRequestsAggregatedNeedsProviderSet);
            assert(s.domain.pending_==&change);
            // Host provider boundary. Save the aggregate only. The actual
            // native kernel links its provider, CommandDB and RPMh transport.
            if (++s.writes==s.failAt) return {IccApplyAssessment::Unknown,false,-1};
            s.domain.pending_=nullptr;
            return {IccApplyAssessment::SourceReturned,true,0};
        }
    };
    Owner *videoOwners[3]{};
    std::vector<std::unique_ptr<NativeNode>> nodes;
    std::vector<std::unique_ptr<NativeRequest>> requests;
    std::vector<std::unique_ptr<Owner>> owners;
    Storage(){
        for (auto &n:Source::nodes){
            ActualNodeFields fields{&floor,&floor,&n.buswidth,&n.channels,nullptr,0,&noBcms,nullptr,nullptr};
            nodes.push_back(std::make_unique<NativeNode>(domain,fields));
            assert(domain.attachActualNode(*nodes.back()));
        }
    }
    Owner *bindPath(const uint32_t *ids,size_t n,NativeRequest **out,NativePath *&path){
        for(size_t i=0;i<n;++i){
            auto it=std::find_if(std::begin(Source::nodes),std::end(Source::nodes),
                [&](const auto &node){return node.id==ids[i];});
            assert(it!=std::end(Source::nodes));
            if(i+1<n)assert(std::find(it->links,it->links+it->linkCount,ids[i+1])!=it->links+it->linkCount);
            requests.push_back(std::make_unique<NativeRequest>(*nodes[it-Source::nodes]));
            out[i]=requests.back().get();
        }
        owners.push_back(std::make_unique<Owner>(*this,out,n));
        path=&owners.back()->path;
        assert(domain.attachActualRequests(*path));
        return owners.back().get();
    }
};
static bool normal(){return true;}
class ZornGen7IccVoter26 {
public:
    Storage *storage_;
    bool sourceReady()const{return storage_;}
    bool prepareCnocSlice(){return IORecursiveLockHaveLock(storage_->domainGate);}
    bool prepareGraphSlice(size_t,size_t,size_t,size_t,size_t,size_t){return prepareCnocSlice();}
    IOReturn setVideoBandwidth(IORecursiveLock *,bool);
};
#include "IrisVideoBandwidth26.inc"

bool has(const uint32_t *ids,size_t n,uint32_t id){return std::find(ids,ids+n,id)!=ids+n;}
int main(){
    // Inject uncertainty at every raise and withdrawal call. Keep a GPU and a
    // display request active for the entire normal two-cycle run.
    for(unsigned failure=0;failure<=6;++failure){
        Storage s;ZornGen7IccVoter26 voter{&s};IORecursiveLock startup{};
        NativeRequest *gpu[Source::path_count]{},*display[Source::display_path_count]{};
        NativePath *path=nullptr;
        auto *g=s.bindPath(Source::gpu_path,Source::path_count,gpu,path);
        auto *d=s.bindPath(Source::display_path,Source::display_path_count,display,path);
        g->setActualBandwidth(24000,100000);d->setActualBandwidth(0,140000);
        s.writes=0;s.failAt=failure;
        auto check=[&](bool video){
            for(size_t i=0;i<s.nodes.size();++i){
                auto id=Source::nodes[i].id;
                const bool gpuHere=has(Source::gpu_path,Source::path_count,id);
                const bool displayHere=has(Source::display_path,Source::display_path_count,id);
                uint32_t avg=gpuHere?24000:0,peak=displayHere?140000:(gpuHere?100000:0);
                if(video)for(auto &r:Source::video_routes)if(has(r.ids,r.count,id))avg+=r.startupAvgKbps;
                const auto &n=*s.nodes[i];assert(n.avg_==avg && n.peak_==peak);
                for(size_t bucket=0;bucket<SourceBucketCount;++bucket){
                    bool enabled=(SourceTagAlways&(1u<<bucket))!=0;
                    assert(n.sum_avg_[bucket]==(enabled?avg:0) && n.max_peak_[bucket]==(enabled?peak:0));
                }
            }
        };
        check(false);
        assert(voter.setVideoBandwidth(&startup,true)==kIOReturnNotReady && !s.writes);
        IORecursiveLockLock(&startup);
        for(unsigned edge=1;edge<=4;++edge){
            bool enable=edge%2;
            auto status=voter.setVideoBandwidth(&startup,enable);
            if(failure && failure<=3*edge){
                assert(status!=0 && s.videoPhase==Storage::VideoPhase::Retained && s.writes==failure);
                assert(voter.setVideoBandwidth(&startup,true)!=0 && voter.setVideoBandwidth(&startup,false)!=0 && s.writes==failure);
                break;
            }
            assert(status==0 && s.transport.binding_count==Source::bcm_count);
            check(enable);
            assert(voter.setVideoBandwidth(&startup,enable)!=0 && s.writes==3*edge);
        }
        IORecursiveLockUnlock(&startup);
    }
    puts("PASS native GPU/display/video request aggregation, two video cycles, six transport fault boundaries");
}
