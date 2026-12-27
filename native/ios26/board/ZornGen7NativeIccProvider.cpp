/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7NativeIccProvider.h"
#include <IOKit/IOLib.h>
namespace ZornGen7Icc {
namespace {
bool cell(const volatile void *p,size_t n)
{
    const uintptr_t a=reinterpret_cast<uintptr_t>(p);
    return a && !(a&(n-1u)) && a<=UINTPTR_MAX-(n-1u);
}
bool span(const void *p,size_t count,size_t capacity,size_t width,size_t alignment)
{
    if (count>capacity || capacity>SIZE_MAX/width) return false;
    if (!count) return true;
    const uintptr_t a=reinterpret_cast<uintptr_t>(p);
    return a && !(a&(alignment-1u)) && a<=UINTPTR_MAX-(count*width-1u);
}
}
using namespace ZornGen7Clock;
NativeIccClock::NativeIccClock(const ActualClockRateConsumer &c,const ActualClockParentFramework &f,
    NativeCcfPrepareNode *const *l):consumer_(c),framework_(f),lifecycle_(l){}
bool NativeIccClock::binding() const
{
    if (!framework_.prepare_gate || !framework_.enable_gate || consumer_.prepare_gate!=framework_.prepare_gate ||
        !cell(consumer_.core,8) || !cell(lifecycle_,8)) return false;
    IORecursiveLockLock(framework_.prepare_gate);
    auto *core=*consumer_.core;auto *life=*lifecycle_;
    const bool ok=core && life && core->fields_.prepare_gate==framework_.prepare_gate && core->topology_.lifecycle==life;
    IORecursiveLockUnlock(framework_.prepare_gate);return ok;
}
NativeProvider::NativeProvider(NativeDomain &d,NativeProviderOps ops,const ActualProviderFields &f)
    :domain_(d),ops_(ops),fields_(f){}
bool NativeDomain::attachActualProvider(NativeProvider &p)
{
    if (!context() || &p.domain_!=this) return false;
    IORecursiveLockLock(gate_);
    const bool ok=!forward_stopped_ && !pending_ && !voter_operation_ && !p.linked_;
    if (ok) {p.domain_next_=providers_;providers_=&p;p.linked_=true;}
    IORecursiveLockUnlock(gate_);return ok;
}
struct NativeConstraintApplication::Allocation {
    Allocation *next;void *original;size_t bytes;
    static void *operator new(size_t,void *p) noexcept {return p;}
};
struct NativeConstraintApplication::CallFrame {
    CallFrame *next=nullptr;NativeNode &node;NativeProvider &owner;
    ClockFrame *clock=nullptr;VoterFrame *voters=nullptr;
    CallFrame(NativeNode &n,NativeProvider &p):node(n),owner(p){}
    static void *operator new(size_t,void *p) noexcept {return p;}
};
struct NativeConstraintApplication::ClockFrame {
    NativeCcfSetRate rate;NativeCcfPrepare prepare;NativeCcfEnable enable;
    NativeCcfDisable disable;NativeCcfUnprepare unprepare;
    RateApplicationResult rate_result{};CcfPrepareResult prepare_result{};CcfEnableResult enable_result{};
    CcfDisableResult disable_result{};CcfUnprepareResult unprepare_result{};
    explicit ClockFrame(NativeIccClock &c):rate(c.consumer_,c.framework_),
        prepare(c.framework_.prepare_gate,c.lifecycle_),enable(c.framework_.enable_gate,c.lifecycle_),
        disable(c.framework_.enable_gate,c.lifecycle_),unprepare(c.framework_.prepare_gate,c.lifecycle_){}
    static void *operator new(size_t,void *p) noexcept {return p;}
};
struct NativeConstraintApplication::VoterFrame {
    VoterFrame *next=nullptr;BcmAggregation aggregate;NativeBcmRpmhCommit commit;
    AggregateResult aggregate_result{};BcmCommitResult commit_result{};
    VoterFrame(BandwidthChange &change,NativeVoter &v,const ActualProviderVoterBinding &b)
        :aggregate(change,v),commit(aggregate,*b.controller,*b.transport){}
    static void *operator new(size_t,void *p) noexcept {return p;}
};
NativeConstraintApplication::NativeConstraintApplication(BandwidthChange &c):change_(c),domain_(c.path_.domain_){}
void NativeConstraintApplication::retain(IccApplyAssessment a,bool available,int32_t raw)
{
    domain_.forward_stopped_=true;result_.assessment=a;
    if (available && raw) {result_.source_return_available=true;result_.source_return=raw;}
}
void *NativeConstraintApplication::allocate(size_t bytes,size_t alignment)
{
    const size_t a=alignment>alignof(Allocation)?alignment:alignof(Allocation);
    if (!bytes || !alignment || (alignment&(alignment-1u)) ||
        a-1u>SIZE_MAX-sizeof(Allocation) || bytes>SIZE_MAX-sizeof(Allocation)-(a-1u)) return nullptr;
    const size_t total=sizeof(Allocation)+bytes+a-1u;void *original=IOMallocZero(total);
    if (!original) return nullptr; // Additional native allocation:NOT source -ENOMEM.
    const uintptr_t base=reinterpret_cast<uintptr_t>(original);
    const uintptr_t at=(base+alignof(Allocation)-1u)&~uintptr_t(alignof(Allocation)-1u);
    auto *owned=new(reinterpret_cast<void *>(at)) Allocation;
    owned->next=allocations_;owned->original=original;owned->bytes=total;allocations_=owned;
    const uintptr_t start=at+sizeof(Allocation);
    return reinterpret_cast<void *>((start+alignment-1u)&~uintptr_t(alignment-1u));
}
bool NativeConstraintApplication::provider(NativeProvider *p) const
{
    return p && &p->domain_==&domain_ && p->linked_;
}
bool NativeConstraintApplication::clock(CallFrame &call,NativeIccClock &c,const ActualNodeProviderFields &f,uint32_t rate)
{
    // Source zero-rate/no-toggle/already-disabled branch invokes no CCF API.
    if (!rate) {
        if (!cell(f.toggle_clock,1)) {retain(IccApplyAssessment::ClockRetained);return false;}
        if (!__atomic_load_n(f.toggle_clock,__ATOMIC_RELAXED)) return true;
        if (!cell(f.clock_enabled,1)) {retain(IccApplyAssessment::ClockRetained);return false;}
        if (!__atomic_load_n(f.clock_enabled,__ATOMIC_RELAXED)) return true;
    }
    if (!c.binding()) {retain(IccApplyAssessment::ClockRetained);return false;}
    auto *storage=allocate(sizeof(ClockFrame),alignof(ClockFrame));
    if (!storage) {retain(IccApplyAssessment::FactoryRetained);return false;}
    auto *frame=new(storage) ClockFrame(c);call.clock=frame; // BEFORE any actual callback.
    if (rate) {
        frame->rate_result=frame->rate.setRateActual(rate);
        if (!frame->rate_result.source_return_available || frame->rate_result.source_return) {
            retain(IccApplyAssessment::ClockRetained,frame->rate_result.source_return_available,frame->rate_result.source_return);return false;
        }
        if (!cell(f.toggle_clock,1)) {retain(IccApplyAssessment::ClockRetained);return false;}
        if (__atomic_load_n(f.toggle_clock,__ATOMIC_RELAXED)) {
            if (!cell(f.clock_enabled,1)) {retain(IccApplyAssessment::ClockRetained);return false;}
            if (!__atomic_load_n(f.clock_enabled,__ATOMIC_RELAXED)) {
                frame->prepare_result=frame->prepare.prepareActual();
                if (!frame->prepare_result.source_return_available || frame->prepare_result.source_return) {
                    retain(IccApplyAssessment::ClockRetained,frame->prepare_result.source_return_available,frame->prepare_result.source_return);return false;
                }
                frame->enable_result=frame->enable.enableActual();
                if (!frame->enable_result.source_return_available || frame->enable_result.source_return) {
                    retain(IccApplyAssessment::ClockRetained,frame->enable_result.source_return_available,frame->enable_result.source_return);return false;
                }
                __atomic_store_n(f.clock_enabled,true,__ATOMIC_RELAXED);
            }
        }
    } else {
            frame->disable_result=frame->disable.disableActual();
            if (!frame->disable_result.source_void_returned) {retain(IccApplyAssessment::ClockRetained);return false;}
            frame->unprepare_result=frame->unprepare.unprepareActual();
            if (!frame->unprepare_result.source_void_returned) {retain(IccApplyAssessment::ClockRetained);return false;}
            __atomic_store_n(f.clock_enabled,false,__ATOMIC_RELAXED);
    }
    return true;
}
bool NativeConstraintApplication::voters(CallFrame &call,NativeProvider &p)
{
    const auto &f=p.fields_;
    if (!cell(f.num_voters,sizeof(size_t))) {retain(IccApplyAssessment::InputUnavailable);return false;}
    const size_t n=__atomic_load_n(f.num_voters,__ATOMIC_RELAXED);
    // Source loop index is int;not an assumed K80 voter limit.
    if (n>INT32_MAX || !span(f.voters,n,f.voters_capacity,sizeof(ActualProviderVoterBinding),alignof(ActualProviderVoterBinding))) {
        retain(IccApplyAssessment::InputUnavailable);return false;
    }
    for (size_t i=0;i<n;++i) {
        const auto &b=f.voters[i];
        if (!cell(b.voter,8)) {retain(IccApplyAssessment::InputUnavailable);return false;}
        auto *v=*b.voter;
        if (!v) continue; // Actual observed NULL source voter returns software0.
        if (&v->domain_!=&domain_ || !v->linked_ || !b.controller || !b.transport) {
            retain(IccApplyAssessment::InputUnavailable);return false;
        }
        auto *storage=allocate(sizeof(VoterFrame),alignof(VoterFrame));
        if (!storage) {retain(IccApplyAssessment::FactoryRetained);return false;}
        auto *frame=new(storage) VoterFrame(change_,*v,b);frame->next=call.voters;call.voters=frame;
        frame->aggregate_result=frame->aggregate.aggregateActualVotes();
        if (frame->aggregate_result.assessment!=AggregateAssessment::ActualBcmVotesNeedNativeTransport) {
            retain(IccApplyAssessment::BcmRetained);return false;
        }
        frame->commit_result=frame->commit.commitActual();
        if (!frame->commit_result.source_return_available || frame->commit_result.source_return) {
            retain(IccApplyAssessment::BcmRetained,frame->commit_result.source_return_available,frame->commit_result.source_return);return false;
        }
    }
    return true;
}
bool NativeConstraintApplication::setNode(NativeNode &node)
{
    const auto &nf=node.fields_;
    if (!provider(nf.provider) || !nf.provider_fields) {retain(IccApplyAssessment::InputUnavailable);return false;}
    const auto &f=*nf.provider_fields;auto &p=*nf.provider;
    auto *storage=allocate(sizeof(CallFrame),alignof(CallFrame));
    if (!storage) {retain(IccApplyAssessment::FactoryRetained);return false;}
    auto *call=new(storage) CallFrame(node,p);call->next=calls_;calls_=call;
    if (!cell(f.scale_numerator,2)) {retain(IccApplyAssessment::InputUnavailable);return false;}
    const uint16_t numerator=__atomic_load_n(f.scale_numerator,__ATOMIC_RELAXED);
    if (numerator) {
        if (!cell(f.scale_denominator,2)) {retain(IccApplyAssessment::InputUnavailable);return false;}
        const uint16_t denominator=__atomic_load_n(f.scale_denominator,__ATOMIC_RELAXED);
        if (denominator) {
            // Source u32 multiplication wraps BEFORE source division.
            node.avg_*=numerator;node.avg_/=denominator;
            node.peak_*=numerator;node.peak_/=denominator;
        }
    }
    if (!cell(f.clock,8)) {retain(IccApplyAssessment::InputUnavailable);return false;}
    if (auto *c=*f.clock) {
        if (!cell(nf.buswidth,2)) {retain(IccApplyAssessment::InputUnavailable);return false;}
        const uint16_t width=__atomic_load_n(nf.buswidth,__ATOMIC_RELAXED);
        if (!width) {retain(IccApplyAssessment::InputUnavailable);return false;}
        const uint32_t peak=node.avg_>node.peak_?node.avg_:node.peak_;
        uint64_t rate=uint64_t(peak)*1000u/width;if (rate>UINT32_MAX) rate=UINT32_MAX;
        if (!clock(*call,*c,f,uint32_t(rate))) return false;
    }
    return voters(*call,p);
}
IccApplyResult NativeConstraintApplication::run()
{
    auto &d=domain_;
    if (!d.context()) return result_;
    IORecursiveLockLock(d.gate_);auto done=[&] {IORecursiveLockUnlock(d.gate_);return result_;};
    if (attempted_) return done();attempted_=true;
    if (d.forward_stopped_ || d.voter_operation_) {result_.assessment=IccApplyAssessment::PredecessorUnavailable;return done();}
    const auto prefix=change_.stageActualRequests();
    if (prefix.assessment!=AggregateAssessment::ActualRequestsAggregatedNeedsProviderSet || d.pending_!=&change_ || !d.pathLocked(change_.path_)) {
        result_.assessment=IccApplyAssessment::PredecessorUnavailable;return done();
    }
    NativeNode *previous=nullptr;int32_t raw=-22; // Exact original apply_constraints initial return.
    const auto &path=change_.path_;
    for (size_t i=0;i<path.count_;++i) {
        auto *next=&path.requests_[i]->node_;auto *p=next->fields_.provider;
        if (!provider(p)) {retain(IccApplyAssessment::InputUnavailable);return done();}
        if (!previous) {previous=next;continue;}
        if (p!=previous->fields_.provider) {
            if (!cell(p->fields_.inter_set,1)) {retain(IccApplyAssessment::InputUnavailable);return done();}
            if (!__atomic_load_n(p->fields_.inter_set,__ATOMIC_RELAXED)) {previous=next;continue;}
        }
        // Callback dispatch belongs to NEXT provider;real qcom callback selects
        // PREVIOUS node and that node's OWN provider,not necessarily NEXT's.
        if (p->ops_!=NativeProviderOps::MiCodeQcomRpmh) {retain(IccApplyAssessment::InputUnavailable);return done();}
        if (!setNode(*previous)) return done();
        raw=0;previous=next;
    }
    if (raw) {retain(IccApplyAssessment::SourceReturned,true,raw);return done();}
    d.pending_=nullptr;
    result_.assessment=IccApplyAssessment::SourceReturned;result_.source_return_available=true;result_.source_return=0;
    return done(); // Whole conditional software/source call,not physical ICC/owner proof.
}
struct NativeConstraintApplication::Owner::Transaction {
    Transaction *next=nullptr;void *original=nullptr;size_t bytes=0;
    BandwidthChange change;NativeConstraintApplication application;IccApplyResult result{};
    Transaction(NativePath &p,uint32_t avg,uint32_t peak):change(p,avg,peak),application(change){}
    static void *operator new(size_t,void *p) noexcept {return p;}
};
NativeConstraintApplication::Owner::Owner(NativePath &p):path_(p),domain_(p.domain_){}
IccApplyResult NativeConstraintApplication::Owner::setActualBandwidth(uint32_t avg,uint32_t peak)
{
    IccApplyResult out{};auto &d=domain_;
    if (!d.context()) return out;
    IORecursiveLockLock(d.gate_);auto done=[&] {IORecursiveLockUnlock(d.gate_);return out;};
    if (stopped_ || d.forward_stopped_ || d.pending_ || d.voter_operation_ || !d.pathLocked(path_)) return done();
    constexpr size_t alignment=alignof(Transaction),total=sizeof(Transaction)+alignment-1u;
    void *original=IOMallocZero(total);
    if (!original) {
        stopped_=true;d.forward_stopped_=true;out.assessment=IccApplyAssessment::FactoryRetained;return done();
    }
    const uintptr_t at=(reinterpret_cast<uintptr_t>(original)+alignment-1u)&~uintptr_t(alignment-1u);
    auto *t=new(reinterpret_cast<void *>(at)) Transaction(path_,avg,peak);
    t->original=original;t->bytes=total;t->next=transactions_;transactions_=t; // BEFORE actual run/IRQ references.
    t->result=t->application.run();out=t->result;
    if (!out.source_return_available || out.source_return) stopped_=true;
    return done(); // All transaction/native request storage remains actual-owner held.
}
}
