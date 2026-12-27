/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7BcmRpmhCommit.h"
namespace ZornGen7Icc {
namespace {
bool cell(const volatile void *p,size_t n)
{
    const uintptr_t a=reinterpret_cast<uintptr_t>(p);
    return a && !(a&(n-1u)) && a<=UINTPTR_MAX-(n-1u);
}
}
NativeBcmRpmhCommit::NativeBcmRpmhCommit(BcmAggregation &a,ZornGen7Rpmh::NativeBatchController &c,
    const ActualVoterRpmhFields &f):aggregate_(a),controller_(c),fields_(f),active_(c),wake_(c),sleep_(c){}
bool NativeBcmRpmhCommit::bindings() const
{
    const auto &f=fields_;
    if (f.binding_count>f.binding_capacity || f.binding_capacity>SIZE_MAX/sizeof(ActualBcmCommandFields)) return false;
    if (!f.binding_count) return true;
    const uintptr_t a=reinterpret_cast<uintptr_t>(f.commands);
    return a && !(a&(alignof(ActualBcmCommandFields)-1u)) &&
        a<=UINTPTR_MAX-(f.binding_count*sizeof(ActualBcmCommandFields)-1u);
}
const ActualBcmCommandFields *NativeBcmRpmhCommit::binding(NativeBcm *b) const
{
    const ActualBcmCommandFields *found=nullptr;
    for (size_t i=0;i<fields_.binding_count;++i) {
        const auto &f=fields_.commands[i];
        if (f.bcm!=b) continue;
        if (found || !cell(f.address,4) || !cell(f.vcd,1) || !__atomic_load_n(f.address,__ATOMIC_RELAXED)) return nullptr;
        found=&f;
    }
    return found;
}
void NativeBcmRpmhCommit::retireCommitCpuLinks()
{
    auto &v=aggregate_.voter_;auto *b=v.commit_head_;
    while (b) {
        auto *next=b->commit_next_;b->commit_prev_=nullptr;b->commit_next_=nullptr;b->commit_linked_=false;b=next;
    }
    v.commit_head_=nullptr;v.commit_tail_=nullptr;
}
bool NativeBcmRpmhCommit::sortAndBuild(uint32_t bucket)
{
    auto &v=aggregate_.voter_;command_count_=0;
    if (bucket>2u || !cell(fields_.tcs_wait,4)) return false;
    for (auto &n:groups_) n=0;
    for (auto *b=v.commit_head_;b;b=b->commit_next_) {
        if (command_count_==64u || !b->commit_linked_ || &b->voter_!=&v || !binding(b)) return false;
        ordered_[command_count_++]=b;
    }
    // Stable source list_sort comparator:ascending actual VCD,unchanged ties.
    for (size_t i=1;i<command_count_;++i) {
        auto *b=ordered_[i];const uint8_t vcd=__atomic_load_n(binding(b)->vcd,__ATOMIC_RELAXED);size_t j=i;
        while (j && __atomic_load_n(binding(ordered_[j-1u])->vcd,__ATOMIC_RELAXED)>vcd) {
            ordered_[j]=ordered_[j-1u];--j;
        }
        ordered_[j]=b;
    }
    for (size_t i=0;i<command_count_;++i) {
        ordered_[i]->commit_prev_=i?ordered_[i-1u]:nullptr;
        ordered_[i]->commit_next_=i+1u<command_count_?ordered_[i+1u]:nullptr;
    }
    v.commit_head_=command_count_?ordered_[0]:nullptr;
    v.commit_tail_=command_count_?ordered_[command_count_-1u]:nullptr;
    const uint32_t waits=__atomic_load_n(fields_.tcs_wait,__ATOMIC_RELAXED);
    size_t batch=0,cur_vcd_size=0;
    for (size_t i=0;i<command_count_;++i) {
        if (batch>=11u) return false;
        auto &b=*ordered_[i];const auto &m=*binding(&b);++cur_vcd_size;
        const bool commit=i+1u==command_count_ ||
            __atomic_load_n(m.vcd,__ATOMIC_RELAXED)!=__atomic_load_n(binding(ordered_[i+1u])->vcd,__ATOMIC_RELAXED);
        if (commit) cur_vcd_size=0;
        const bool valid=b.vote_x_[bucket] || b.vote_y_[bucket];
        const uint64_t x=b.vote_x_[bucket]>0x3fffu?0x3fffu:b.vote_x_[bucket];
        const uint64_t y=b.vote_y_[bucket]>0x3fffu?0x3fffu:b.vote_y_[bucket];
        commands_[i].addr=__atomic_load_n(m.address,__ATOMIC_RELAXED);
        commands_[i].data=(uint32_t(commit)<<30)|(uint32_t(valid)<<29)|(uint32_t(x)<<14)|uint32_t(y);
        commands_[i].wait=commit && (waits&(1u<<bucket));
        ++groups_[batch];
        if (groups_[batch]>=16u) {
            if (!commit) {
                if (batch+1u>=11u || cur_vcd_size>groups_[batch]) return false;
                groups_[batch]-=uint32_t(cur_vcd_size);groups_[batch+1u]=uint32_t(cur_vcd_size);
            }
            ++batch;
        }
    }
    return true;
}
void NativeBcmRpmhCommit::retain(BcmCommitAssessment a,const ZornGen7Rpmh::NativeBatchResult *r)
{
    aggregate_.voter_.domain_.forward_stopped_=true;result_.assessment=a;
    if (r && r->source_return_available && r->source_return) {
        result_.source_return_available=true;result_.source_return=r->source_return;
    }
}
bool NativeBcmRpmhCommit::actualBatchComplete(const ZornGen7Rpmh::NativeBatchResult &r)
{
    using namespace ZornGen7Rpmh;
    if (!r.source_return_available || r.source_return) {retain(BcmCommitAssessment::NativeBatchRetained,&r);return false;}
    if (r.assessment==NativeBatchAssessment::SourceStandaloneReturned && r.standalone_source_skip) {
        result_.standalone_source_observed=true;return true; // Actual explicit source software skip only.
    }
    if (r.assessment!=NativeBatchAssessment::SourceFirstPayloadReturned || r.unconsumed_command_suffix ||
        size_t(r.commands_consumed)!=command_count_) {
        retain(BcmCommitAssessment::UnconsumedCommandGroups,&r);return false;
    }
    return true;
}
BcmCommitResult NativeBcmRpmhCommit::commitActual()
{
    using namespace ZornGen7Rpmh;
    auto &v=aggregate_.voter_;auto &d=v.domain_;
    if (!d.context() || !v.gate_) return result_;
    IORecursiveLockLock(d.gate_);IORecursiveLockLock(v.gate_);
    auto done=[&] {IORecursiveLockUnlock(v.gate_);IORecursiveLockUnlock(d.gate_);return result_;};
    if (attempted_) return done();attempted_=true;
    if (d.forward_stopped_ || !v.linked_ || v.pending_!=&aggregate_ || !aggregate_.predecessorLocked() ||
        aggregate_.result_.assessment!=AggregateAssessment::ActualBcmVotesNeedNativeTransport) {
        result_.assessment=BcmCommitAssessment::PredecessorUnavailable;return done();
    }
    if (!cell(fields_.crm_present,1)) {retain(BcmCommitAssessment::InputUnavailable,nullptr);return done();}
    if (__atomic_load_n(fields_.crm_present,__ATOMIC_RELAXED)) {
        retain(BcmCommitAssessment::NeedsActualCrm,nullptr);return done();
    }
    if (controller_.gate_!=d.gate_ || !cell(fields_.has_amc,1) || !bindings()) {
        retain(BcmCommitAssessment::InputUnavailable,nullptr);return done();
    }
    const bool amc=__atomic_load_n(fields_.has_amc,__ATOMIC_RELAXED);
    auto complete=[&] {
        retireCommitCpuLinks();v.pending_=nullptr;result_.commit_cpu_links_retired=true;
        result_.assessment=BcmCommitAssessment::SourceReturned;result_.source_return_available=true;result_.source_return=0;
        return done(); // Domain bandwidth barrier and all real resources remain.
    };
    if (amc) {
        if (!sortAndBuild(0)) {retain(BcmCommitAssessment::InputUnavailable,nullptr);return done();}
        if (!groups_[0]) {
            if (command_count_) {retain(BcmCommitAssessment::UnconsumedCommandGroups,nullptr);return done();}
            return complete(); // Exact empty AMC source goto-out,not hardware success.
        }
        result_.active=active_.beginActual(NativeCacheState::ActiveOnly,commands_,groups_[0],command_count_);
        if (!actualBatchComplete(result_.active)) return done();
    }
    result_.invalidate=controller_.invalidateActual();
    if (!result_.invalidate.source_step_returned) {retain(BcmCommitAssessment::NativeBatchRetained,nullptr);return done();}
    result_.standalone_source_observed|=result_.invalidate.standalone_source_skip;
    retireCommitCpuLinks();
    for (auto *b=v.ws_head_;b;) {
        auto *next=b->ws_next_;
        if (&b->voter_!=&v || !b->ws_linked_) {retain(BcmCommitAssessment::InputUnavailable,nullptr);return done();}
        if (!amc || b->vote_x_[1]!=b->vote_x_[2] || b->vote_y_[1]!=b->vote_y_[2]) {
            b->commit_prev_=v.commit_tail_;b->commit_next_=nullptr;
            if (v.commit_tail_) v.commit_tail_->commit_next_=b;else v.commit_head_=b;
            v.commit_tail_=b;b->commit_linked_=true;
        } else {
            if (b->ws_prev_) b->ws_prev_->ws_next_=b->ws_next_;else v.ws_head_=b->ws_next_;
            if (b->ws_next_) b->ws_next_->ws_prev_=b->ws_prev_;else v.ws_tail_=b->ws_prev_;
            b->ws_prev_=nullptr;b->ws_next_=nullptr;b->ws_linked_=false;
        }
        b=next;
    }
    if (!v.commit_head_) return complete();
    if (!sortAndBuild(1)) {retain(BcmCommitAssessment::InputUnavailable,nullptr);return done();}
    if (!groups_[0]) {retain(BcmCommitAssessment::UnconsumedCommandGroups,nullptr);return done();}
    result_.wake=wake_.beginActual(NativeCacheState::WakeOnly,commands_,groups_[0],command_count_);
    if (!actualBatchComplete(result_.wake)) return done();
    if (!sortAndBuild(2)) {retain(BcmCommitAssessment::InputUnavailable,nullptr);return done();}
    if (!groups_[0]) {retain(BcmCommitAssessment::UnconsumedCommandGroups,nullptr);return done();}
    result_.sleep=sleep_.beginActual(NativeCacheState::Sleep,commands_,groups_[0],command_count_);
    if (!actualBatchComplete(result_.sleep)) return done();
    return complete();
}
}
