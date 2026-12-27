/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7NativeIccVoterOperation.h"
#include <IOKit/IOLib.h>
namespace ZornGen7Icc {
namespace {
bool cell(const volatile void *p,size_t width)
{const uintptr_t a=reinterpret_cast<uintptr_t>(p);return a && !(a&(width-1u)) && a<=UINTPTR_MAX-(width-1u);}
}
NativeBcmVoterOperation::NativeBcmVoterOperation(NativeBcm &b,ZornGen7Rpmh::NativeBatchController &c,
    const ActualVoterRpmhFields &f,volatile bool *keepalive,const volatile bool *qos,VoterOperationKind kind):
    bcm_(b),keepalive_(keepalive),qos_needed_(qos),kind_(kind),aggregate_(*this),commit_(aggregate_,c,f){}
VoterOperationResult NativeBcmVoterOperation::run()
{
    auto &v=bcm_.voter_;auto &d=v.domain_;
    if(!d.context() || !v.gate_)return result_;
    IORecursiveLockLock(d.gate_);auto finish=[&]{const auto r=result_;IORecursiveLockUnlock(d.gate_);return r;};
    if(attempted_)return finish();attempted_=true;
    if(d.forward_stopped_ || d.pending_ || d.voter_operation_ || !v.linked_ ||
       !cell(keepalive_,1) || keepalive_!=bcm_.fields_.keepalive)return finish();
    const bool prior=__atomic_load_n(keepalive_,__ATOMIC_RELAXED);
    if(kind_==VoterOperationKind::InitialKeepalive) {
        if(!cell(bcm_.fields_.keepalive_early,1) || (!prior && !__atomic_load_n(bcm_.fields_.keepalive_early,__ATOMIC_RELAXED)))return finish();
    }else if(!cell(qos_needed_,1) || !__atomic_load_n(qos_needed_,__ATOMIC_RELAXED))return finish();
    d.voter_operation_=this;
    if(kind_==VoterOperationKind::QosProxyAcquire) {
        __atomic_store_n(keepalive_,true,__ATOMIC_RELAXED);result_.temporary_keepalive_stored=true;
    }
    auto restore=[&]{
        if(kind_==VoterOperationKind::QosProxyAcquire) {
            __atomic_store_n(keepalive_,prior,__ATOMIC_RELAXED);result_.original_keepalive_restored=true;
        }
    };
    auto retain=[&](VoterOperationAssessment a){d.forward_stopped_=true;result_.assessment=a;restore();return finish();};
    if(!d.queueBcmLocked(bcm_))return retain(VoterOperationAssessment::AggregateRetained);
    queued_=true;result_.aggregate=aggregate_.aggregateActualVotes();
    if(result_.aggregate.assessment!=AggregateAssessment::ActualBcmVotesNeedNativeTransport)
        return retain(VoterOperationAssessment::AggregateRetained);
    result_.commit=commit_.commitActual();restore();
    if(!result_.commit.source_return_available || result_.commit.source_return || !result_.commit.commit_cpu_links_retired) {
        d.forward_stopped_=true;result_.assessment=VoterOperationAssessment::CommitRetained;
        if(result_.commit.source_return_available && result_.commit.source_return) {
            result_.source_return_available=true;result_.source_return=result_.commit.source_return;
        }
        return finish();
    }
    d.voter_operation_=nullptr;result_.domain_barrier_retired=true;
    result_.assessment=VoterOperationAssessment::SourceReturned;result_.source_return_available=true;result_.source_return=0;
    return finish(); // Known conditional source return, never hardware/stop rights.
}
struct NativeBcmVoterOperation::Owner::Transaction {
    Transaction *next=nullptr;void *original=nullptr;size_t bytes=0;
    NativeBcmVoterOperation operation;VoterOperationResult result{};
    Transaction(NativeBcm &b,ZornGen7Rpmh::NativeBatchController &c,const ActualVoterRpmhFields &f,
        volatile bool *keepalive,const volatile bool *qos,VoterOperationKind kind):operation(b,c,f,keepalive,qos,kind){}
    static void *operator new(size_t,void *p)noexcept{return p;}
};
NativeBcmVoterOperation::Owner::Owner(NativeBcm &b,ZornGen7Rpmh::NativeBatchController &c,
    const ActualVoterRpmhFields &f,volatile bool *keepalive,const volatile bool *qos):
    bcm_(b),controller_(c),fields_(f),keepalive_(keepalive),qos_needed_(qos){}
VoterOperationResult NativeBcmVoterOperation::Owner::perform(VoterOperationKind kind)
{
    VoterOperationResult out{};auto &d=bcm_.voter_.domain_;
    if(!d.context())return out;IORecursiveLockLock(d.gate_);
    auto finish=[&]{IORecursiveLockUnlock(d.gate_);return out;};
    if(stopped_ || d.forward_stopped_ || d.pending_ || d.voter_operation_)return finish();
    bool *done=kind==VoterOperationKind::InitialKeepalive?&initialized_:kind==VoterOperationKind::QosProxyAcquire?&acquired_:&recommitted_;
    if(!cell(keepalive_,1) || keepalive_!=bcm_.fields_.keepalive || !cell(bcm_.fields_.keepalive_early,1))return finish();
    const bool sourceNeedsInitial=__atomic_load_n(keepalive_,__ATOMIC_RELAXED) || __atomic_load_n(bcm_.fields_.keepalive_early,__ATOMIC_RELAXED);
    if(*done || (kind==VoterOperationKind::InitialKeepalive && (acquired_ || recommitted_)) ||
       (kind==VoterOperationKind::QosProxyAcquire && sourceNeedsInitial && !initialized_) ||
       (kind==VoterOperationKind::QosProxyRecommit && !acquired_)) {
        out.assessment=VoterOperationAssessment::PredecessorUnavailable;return finish();
    }
    constexpr size_t alignment=alignof(Transaction),bytes=sizeof(Transaction)+alignment-1u;
    void *memory=IOMallocZero(bytes);
    if(!memory){stopped_=true;d.forward_stopped_=true;out.assessment=VoterOperationAssessment::FactoryRetained;return finish();}
    const uintptr_t at=(reinterpret_cast<uintptr_t>(memory)+alignment-1u)&~uintptr_t(alignment-1u);
    auto *t=new(reinterpret_cast<void *>(at))Transaction(bcm_,controller_,fields_,keepalive_,qos_needed_,kind);
    t->original=memory;t->bytes=bytes;t->next=transactions_;transactions_=t; // BEFORE any live callback.
    t->result=t->operation.run();out=t->result;
    if(out.assessment==VoterOperationAssessment::SourceReturned && out.source_return_available && !out.source_return)*done=true;
    else stopped_=true;
    return finish(); // All earlier native requests and storage remain owned.
}
VoterOperationResult NativeBcmVoterOperation::Owner::initializeKeepalive(){return perform(VoterOperationKind::InitialKeepalive);}
VoterOperationResult NativeBcmVoterOperation::Owner::acquireQosProxy(){return perform(VoterOperationKind::QosProxyAcquire);}
VoterOperationResult NativeBcmVoterOperation::Owner::recommitAfterNormalQosUse(){return perform(VoterOperationKind::QosProxyRecommit);}
}
