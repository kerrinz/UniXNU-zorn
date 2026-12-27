/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7RpmhXoClock.h"
#include <IOKit/IOLib.h>
namespace ZornGen7Rpmh {
namespace {
uint32_t le32(const uint8_t *p) {return uint32_t(p[0])|(uint32_t(p[1])<<8u)|(uint32_t(p[2])<<16u)|(uint32_t(p[3])<<24u);}
}
struct NativeRpmhXoPair::Allocation {Allocation *next;void *base;size_t bytes;};
struct NativeRpmhXoPair::Request {
    Request *next=nullptr;TcsCommand command{};SynchronousRequest synchronous;AsynchronousRequest asynchronous;
    XoClockResult result{};
    explicit Request(NativeReservation &r):synchronous(r),asynchronous(r){}
    static void *operator new(size_t,void *p) noexcept {return p;}
};
NativeRpmhXoPair::NativeRpmhXoPair(const ActualXoCommandDbSnapshot &snapshot,IORecursiveLock *ccf,
    IOLock *clock,NativeCommandCache &cache,NativeReservation &reservation):
    input_(snapshot),resource_route_(false),ccf_gate_(ccf),clock_mutex_(clock),cache_(cache),reservation_(reservation){}
NativeRpmhXoPair::NativeRpmhXoPair(NativeCommandDbResourceReader &reader,IORecursiveLock *ccf,
    IOLock *clock,NativeCommandCache &cache,NativeReservation &reservation):
    input_(reader),resource_route_(true),ccf_gate_(ccf),clock_mutex_(clock),cache_(cache),reservation_(reservation){}
bool NativeRpmhXoPair::normal()
{constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);return !(__builtin_arm_rsr64("DAIF")&aif);}
bool NativeRpmhXoPair::overlap(const void *a,size_t n,const void *b,size_t m)
{
    if(!n || !m)return false;const uintptr_t x=reinterpret_cast<uintptr_t>(a),y=reinterpret_cast<uintptr_t>(b);
    if(!x || !y || n-1u>UINTPTR_MAX-x || m-1u>UINTPTR_MAX-y)return true;
    return x<=y+m-1u && y<=x+n-1u;
}
void *NativeRpmhXoPair::allocate(size_t bytes,size_t alignment)
{
    const size_t a=alignment>alignof(Allocation)?alignment:alignof(Allocation);
    if(!bytes || !a || (a&(a-1u)) || a-1u>SIZE_MAX-sizeof(Allocation) || bytes>SIZE_MAX-sizeof(Allocation)-(a-1u))return nullptr;
    const size_t total=sizeof(Allocation)+bytes+a-1u;void *base=IOMallocZero(total);if(!base)return nullptr;
    const uintptr_t at=reinterpret_cast<uintptr_t>(base),header=(at+alignof(Allocation)-1u)&~uintptr_t(alignof(Allocation)-1u);
    auto *owned=reinterpret_cast<Allocation *>(header);owned->base=base;owned->bytes=total;owned->next=allocations_;allocations_=owned;
    return reinterpret_cast<void *>((header+sizeof(Allocation)+alignment-1u)&~uintptr_t(alignment-1u));
}
XoClockBindingResult NativeRpmhXoPair::bindActualCommandDb()
{
    if(!normal() || !ccf_gate_ || !clock_mutex_)return {};
    IORecursiveLockLock(ccf_gate_);IOLockLock(clock_mutex_);
    auto done=[&] {const auto out=binding_;IOLockUnlock(clock_mutex_);IORecursiveLockUnlock(ccf_gate_);return out;};
    if(binding_attempted_)return done();binding_attempted_=true;
    if(resource_route_) {
        binding_.file_status=ZCDF_ARGUMENT; // No strict file/version qualification.
        if(!input_.reader)return done();
        constexpr uint8_t resource[8]={'x','o','.','l','v','l',0,0};
        CommandDbResource actual;const auto raw=input_.reader->copyActualAddress(resource,actual);
        if(raw==CommandDbReadStatus::Missing || (raw==CommandDbReadStatus::Available && !actual.address)) {
            binding_.assessment=XoClockBindingAssessment::SourceResourceMissing;
            binding_.source_return_available=true;binding_.source_return=-19;return done();
        }
        if(raw!=CommandDbReadStatus::Available)return done();
        address_=actual.address;bound_=true;binding_.assessment=XoClockBindingAssessment::SourceResourceBound;
        binding_.source_return_available=true;binding_.source_return=0;return done();
    }
    const auto &s=input_.snapshot;
    if(s.scratch_capacity>ZCDF_MAX_ENTRIES || overlap(s.bytes,s.byte_count,this,sizeof(*this)) ||
       overlap(s.scratch,s.scratch_capacity*sizeof(*s.scratch),this,sizeof(*this)))return done();
    ZornCommandDbFileSummary summary{};binding_.file_status=ZornCommandDbDecodeFile(s.bytes,s.byte_count,s.scratch,s.scratch_capacity,&summary);
    if(binding_.file_status!=ZCDF_OK){binding_.assessment=XoClockBindingAssessment::FileRejected;return done();}
    if(le32(summary.header_raw)!=s.independently_expected_version){binding_.assessment=XoClockBindingAssessment::VersionUnavailable;return done();}
    constexpr uint8_t resource[8]={'x','o','.','l','v','l',0,0};
    const ZornCommandDbFileEntry *entry=nullptr;
    for(size_t i=0;i<summary.entry_count;++i) {
        bool same=true;for(size_t j=0;j<sizeof(resource);++j)if(s.scratch[i].raw[j]!=resource[j]){same=false;break;}
        if(same){entry=&s.scratch[i];break;}
    }
    // Actual decoder not-found/zero reproduces cmd_db_read_addr's source0,
    // then this exact non-optional source clock probe returns -ENODEV.
    if(!entry || !le32(entry->raw+16)) {
        binding_.assessment=XoClockBindingAssessment::SourceResourceMissing;
        binding_.source_return_available=true;binding_.source_return=-19;return done();
    }
    // The decoder validated the exact auxiliary FILE extent, including empty
    // data. ARC clock use does not consume a BCM unit or invent auxiliary data.
    address_=le32(entry->raw+16);bound_=true;binding_.assessment=XoClockBindingAssessment::SourceResourceBound;
    binding_.source_return_available=true;binding_.source_return=0;return done();
}
XoClockResult NativeRpmhXoPair::changeWithActualHeldGate(IORecursiveLock *gate,bool active_only,bool enable)
{
    if(!normal() || !gate || gate!=ccf_gate_ || !IORecursiveLockHaveLock(gate) || !clock_mutex_)return {};
    IOLockLock(clock_mutex_);XoClockResult result{};
    auto done=[&] {last_=result;IOLockUnlock(clock_mutex_);return result;};
    if(!bound_ || stopped_)return done();
    const unsigned index=active_only?1u:0u;auto &clock=channels_[index];auto &peer=channels_[1u-index];
    const uint32_t mask=active_only?6u:7u;
    clock.state=enable?mask:0u;clock.aggregate=clock.state|peer.state;peer.aggregate=clock.aggregate;
    const uint32_t aggregate=clock.aggregate;const uint32_t changed=clock.last_sent^aggregate;
    if(!changed) {
        clock.last_sent=aggregate;peer.last_sent=aggregate;result.no_command=true;
        result.assessment=XoClockAssessment::SourceAggregateReturned;result.source_return_available=true;result.source_return=0;return done();
    }
    void *storage=allocate(sizeof(Request),alignof(Request));
    if(!storage){result.assessment=XoClockAssessment::NativeAllocationRefused;stopped_=true;return done();}
    auto *request=new(storage) Request(reservation_);request->next=requests_;requests_=request;
    request->command.addr=address_; // Real decoded source byte address, not a map/owner grant.
    for(unsigned state=0;state<=2u;++state) {
        if(!(changed&(1u<<state)))continue;
        if(aggregate&(1u<<state))request->command.data=3u; // Source on-value; intentionally not re-zeroed between states.
        result.cache=cache_.cacheActual(static_cast<NativeCacheState>(state),&request->command,1);
        auto reject=[&](bool available,int32_t raw,XoClockAssessment assessment) {
            result.assessment=assessment;result.source_return_available=available;result.source_return=raw;
            // Original known source error restores only this clock's CPU state.
            // Unknown outcome does not invent an errno or software rollback.
            if(available && raw)clock.state=enable?0u:mask;
            stopped_=true;request->result=result;return done();
        };
        if(!result.cache.source_return_available || result.cache.source_return)
            return reject(result.cache.source_return_available,result.cache.source_return,XoClockAssessment::CacheRetained);
        if(state==2u) {
            if(aggregate) {
                result.synchronous=request->synchronous.beginAndWaitActual(&request->command,1);
                if(!result.synchronous.source_return_available || result.synchronous.source_return)
                    return reject(result.synchronous.source_return_available,result.synchronous.source_return,XoClockAssessment::SyncRetained);
            } else {
                result.asynchronous=request->asynchronous.beginActualActive(&request->command,1);
                if(!result.asynchronous.source_return_available || result.asynchronous.source_return)
                    return reject(result.asynchronous.source_return_available,result.asynchronous.source_return,XoClockAssessment::AsyncRetained);
            }
        }
        ++result.states_returned;
    }
    clock.last_sent=aggregate;peer.last_sent=aggregate;
    result.assessment=XoClockAssessment::SourceAggregateReturned;result.source_return_available=true;result.source_return=0;
    request->result=result;return done();
}
}
