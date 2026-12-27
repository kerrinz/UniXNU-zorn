/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7NativeIccAggregate.h"
#include "ZornGen7NativeIccVoterOperation.h"
namespace ZornGen7Icc {
namespace {
bool cell(const volatile void *p,size_t n)
{
    const uintptr_t a=reinterpret_cast<uintptr_t>(p);
    return a && !(a&(n-1u)) && a<=UINTPTR_MAX-(n-1u);
}
template<class T> bool array(T *const *p,size_t count,size_t capacity)
{
    if (count>capacity || capacity>SIZE_MAX/sizeof(T *)) return false;
    if (!count) return true;
    const uintptr_t a=reinterpret_cast<uintptr_t>(p);
    return a && !(a&(alignof(T *)-1u)) && a<=UINTPTR_MAX-(count*sizeof(T *)-1u);
}
// Source bcm_div:only nonzero sub-unit votes round to1;not a general ceil.
uint64_t bcmDiv(uint64_t n,uint32_t d) {return n && n<d?1:n/d;}
}
NativeDomain::NativeDomain(IORecursiveLock *gate,const volatile bool *synced):gate_(gate),synced_(synced){}
NativeNode::NativeNode(NativeDomain &d,const ActualNodeFields &f):domain_(d),fields_(f){}
NativeRequest::NativeRequest(NativeNode &n):node_(n){}
NativePath::NativePath(NativeDomain &d,NativeRequest *const *r,size_t n,size_t capacity)
    :domain_(d),requests_(r),count_(n),capacity_(capacity){}
NativeVoter::NativeVoter(NativeDomain &d,IORecursiveLock *gate,const volatile bool *init)
    :domain_(d),gate_(gate),init_(init){}
NativeBcm::NativeBcm(NativeVoter &v,const ActualBcmFields &f):voter_(v),fields_(f){}
BandwidthChange::BandwidthChange(NativePath &p,uint32_t avg,uint32_t peak):path_(p),avg_(avg),peak_(peak){}
BcmAggregation::BcmAggregation(BandwidthChange &c,NativeVoter &v):change_(&c),voter_(v){}
BcmAggregation::BcmAggregation(NativeBcmVoterOperation &o):operation_(&o),voter_(o.bcm_.voter_){}
bool BcmAggregation::predecessorLocked() const
{
    const auto &d=voter_.domain_;
    if(!d.gate_ || !IORecursiveLockHaveLock(d.gate_) || d.forward_stopped_)return false;
    if(change_)return !operation_ && !d.voter_operation_ && &change_->path_.domain_==&d && d.pending_==change_ &&
        change_->result_.assessment==AggregateAssessment::ActualRequestsAggregatedNeedsProviderSet;
    return operation_ && !d.pending_ && d.voter_operation_==operation_ && operation_->queued_ && &operation_->bcm_.voter_==&voter_;
}
bool NativeDomain::context() const
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    return gate_ && (__builtin_arm_rsr64("DAIF")&aif)==0;
}
bool NativeDomain::attachActualNode(NativeNode &n)
{
    if (!context() || &n.domain_!=this) return false;
    IORecursiveLockLock(gate_);
    bool ok=!forward_stopped_ && !pending_ && !voter_operation_ && !n.linked_;
    if (ok) {n.domain_next_=nodes_;nodes_=&n;n.linked_=true;}
    IORecursiveLockUnlock(gate_);return ok;
}
bool NativeDomain::attachActualVoter(NativeVoter &v)
{
    if (!context() || &v.domain_!=this || !v.gate_ || v.gate_==gate_) return false;
    IORecursiveLockLock(gate_);
    bool ok=!forward_stopped_ && !pending_ && !voter_operation_ && !v.linked_;
    if (ok) {v.domain_next_=voters_;voters_=&v;v.linked_=true;}
    IORecursiveLockUnlock(gate_);return ok;
}
bool NativeDomain::attachActualRequests(NativePath &p)
{
    if (!context() || &p.domain_!=this || !p.count_ || p.count_>INT32_MAX ||
        !array(p.requests_,p.count_,p.capacity_)) return false;
    IORecursiveLockLock(gate_);auto done=[&](bool ok) {IORecursiveLockUnlock(gate_);return ok;};
    if (forward_stopped_ || pending_ || voter_operation_ || p.attached_) return done(false);
    for (size_t i=0;i<p.count_;++i) {
        auto *r=p.requests_[i];
        if (!r || r->path_ || &r->node_.domain_!=this || !r->node_.linked_ ||
            r->node_.request_count_==SIZE_MAX) return done(false);
        for (size_t j=0;j<i;++j) if (p.requests_[j]==r) return done(false);
    }
    // Exact path_init reverse traversal + hlist_add_head request order.
    for (size_t i=p.count_;i>0;--i) {
        auto &r=*p.requests_[i-1u];r.path_=&p;r.node_next_=r.node_.requests_;
        r.node_.requests_=&r;++r.node_.request_count_;
    }
    p.attached_=true;return done(true);
}
bool NativeDomain::pathLocked(const NativePath &p) const
{
    if (!IORecursiveLockHaveLock(gate_) || &p.domain_!=this || !p.attached_ ||
        !p.count_ || p.count_>INT32_MAX || !array(p.requests_,p.count_,p.capacity_)) return false;
    for (size_t i=0;i<p.count_;++i) {
        const auto *r=p.requests_[i];
        if (!r || r->path_!=&p || &r->node_.domain_!=this || !r->node_.linked_) return false;
    }
    return true;
}
TagResult NativePath::storeActualTag(uint32_t tag)
{
    TagResult out{};auto &d=domain_;
    if (!d.context()) return out;
    IORecursiveLockLock(d.gate_);auto done=[&] {IORecursiveLockUnlock(d.gate_);return out;};
    if (d.forward_stopped_ || !d.pathLocked(*this)) return done();
    if (d.pending_ || d.voter_operation_) {out.assessment=TagAssessment::PendingProviderSet;return done();}
    for (size_t i=0;i<count_;++i) requests_[i]->tag_=tag;
    out.assessment=TagAssessment::ActualRequestTagsStored;return done();
}
bool NativeDomain::queueBcmLocked(NativeBcm &b)
{
    auto &v=b.voter_;
    if (!IORecursiveLockHaveLock(gate_) || &v.domain_!=this || !v.linked_ || !v.gate_) return false;
    IORecursiveLockLock(v.gate_);
    if (v.pending_) {IORecursiveLockUnlock(v.gate_);return false;}
    if (!b.commit_linked_) {
        b.commit_prev_=v.commit_tail_;
        if (v.commit_tail_) v.commit_tail_->commit_next_=&b;else v.commit_head_=&b;
        v.commit_tail_=&b;b.commit_linked_=true;
    }
    if (!b.ws_linked_) {
        b.ws_prev_=v.ws_tail_;
        if (v.ws_tail_) v.ws_tail_->ws_next_=&b;else v.ws_head_=&b;
        v.ws_tail_=&b;b.ws_linked_=true;
    }
    IORecursiveLockUnlock(v.gate_);return true;
}
bool BandwidthChange::aggregateNodeLocked(NativeNode &n)
{
    auto &d=path_.domain_;const auto &f=n.fields_;
    n.avg_=0;n.peak_=0;
    for (size_t i=0;i<SourceBucketCount;++i) {n.sum_avg_[i]=0;n.max_peak_[i]=0;n.perf_mode_[i]=false;}
    if (!cell(f.num_bcms,sizeof(size_t))) return false;
    const size_t bcms=__atomic_load_n(f.num_bcms,__ATOMIC_RELAXED);
    if (bcms>3u || !array(f.bcms,bcms,f.bcm_capacity)) return false;
    for (size_t i=0;i<bcms;++i) if (!f.bcms[i] || !d.queueBcmLocked(*f.bcms[i])) return false;
    if (!cell(f.init_avg,4) || !cell(f.init_peak,4) || !cell(d.synced_,1)) return false;
    size_t visited=0;
    for (auto *r=n.requests_;r;r=r->node_next_) {
        if (visited==n.request_count_ || &r->node_!=&n || !r->path_) return false;
        ++visited;
        const uint32_t avg=r->enabled_?r->avg_:0,peak=r->enabled_?r->peak_:0;
        const uint32_t tag=r->tag_?r->tag_:SourceTagAlways;
        const uint32_t floor_avg=__atomic_load_n(f.init_avg,__ATOMIC_RELAXED);
        const uint32_t floor_peak=__atomic_load_n(f.init_peak,__ATOMIC_RELAXED);
        for (size_t i=0;i<SourceBucketCount;++i) {
            if (tag&(1u<<i)) {
                n.sum_avg_[i]+=avg;
                const uint32_t prior=uint32_t(n.max_peak_[i]); // Exact source max_t(u32).
                n.max_peak_[i]=prior>peak?prior:peak;
                if ((tag&SourceTagPerfMode) && (avg || peak)) n.perf_mode_[i]=true;
            }
            // qcom floor applies to EVERY bucket,even a bucket absent from tag.
            if (floor_avg || floor_peak) {
                if (n.sum_avg_[i]<floor_avg) n.sum_avg_[i]=floor_avg;
                if (n.max_peak_[i]<floor_peak) n.max_peak_[i]=floor_peak;
            }
        }
        n.avg_+=avg;if (n.peak_<peak) n.peak_=peak;
        // Core boot floor is INSIDE each request iteration,not after the loop.
        if (!__atomic_load_n(d.synced_,__ATOMIC_RELAXED)) {
            if (n.avg_<floor_avg) n.avg_=floor_avg;
            if (n.peak_<floor_peak) n.peak_=floor_peak;
        }
    }
    return visited==n.request_count_;
}
AggregateResult BandwidthChange::stageActualRequests()
{
    auto &d=path_.domain_;
    if (!d.context()) return result_;
    IORecursiveLockLock(d.gate_);auto done=[&] {IORecursiveLockUnlock(d.gate_);return result_;};
    if (attempted_) return done();attempted_=true;
    if (d.forward_stopped_ || !d.pathLocked(path_)) return done();
    if (d.pending_ || d.voter_operation_) {result_.assessment=AggregateAssessment::PendingProviderSet;return done();}
    d.pending_=this;
    for (size_t i=0;i<path_.count_;++i) {
        auto &r=*path_.requests_[i];r.avg_=avg_;r.peak_=peak_;
        if (!aggregateNodeLocked(r.node_)) {
            d.forward_stopped_=true;result_.assessment=AggregateAssessment::RetainedUncertainty;return done();
        }
    }
    result_.assessment=AggregateAssessment::ActualRequestsAggregatedNeedsProviderSet;
    return done(); // NO apply_constraints/source0 or rollback/reapply here.
}
bool BcmAggregation::bcmNodesLocked(const NativeBcm &b) const
{
    const auto &f=b.fields_;auto &d=voter_.domain_;
    if (!cell(f.num_nodes,sizeof(size_t))) return false;
    const size_t count=__atomic_load_n(f.num_nodes,__ATOMIC_RELAXED);
    if (!array(f.nodes,count,f.node_capacity)) return false;
    for (size_t i=0;i<count;++i) if (!f.nodes[i] || &f.nodes[i]->domain_!=&d || !f.nodes[i]->linked_) return false;
    return true;
}
bool BcmAggregation::aggregateMaskLocked(NativeBcm &b,uint32_t mask)
{
    const auto &f=b.fields_;
    if (!cell(f.perf_mode_mask,4) || !cell(f.keepalive,1)) return false;
    const uint32_t perf=__atomic_load_n(f.perf_mode_mask,__ATOMIC_RELAXED);
    const size_t count=__atomic_load_n(f.num_nodes,__ATOMIC_RELAXED);
    for (size_t k=0;k<SourceBucketCount;++k) {
        b.vote_x_[k]=0;b.vote_y_[k]=0;
        for (size_t i=0;i<count;++i) {
            const auto &n=*f.nodes[i];
            if (n.sum_avg_[k] || n.max_peak_[k]) b.vote_y_[k]|=mask;
            if (n.perf_mode_[k]) b.vote_y_[k]|=perf;
        }
    }
    if (__atomic_load_n(f.keepalive,__ATOMIC_RELAXED)) {b.vote_y_[0]|=mask;b.vote_y_[1]|=mask;}
    return true;
}
bool BcmAggregation::aggregateNumericLocked(NativeBcm &b)
{
    const auto &f=b.fields_;
    if (!cell(f.unit,4) || !cell(f.width,2) || !cell(f.vote_scale,8) ||
        !cell(f.keepalive,1) || !cell(f.keepalive_early,1)) return false;
    const uint32_t unit=__atomic_load_n(f.unit,__ATOMIC_RELAXED);
    const uint16_t width=__atomic_load_n(f.width,__ATOMIC_RELAXED);
    const uint64_t scale=__atomic_load_n(f.vote_scale,__ATOMIC_RELAXED);
    if (!unit) return false; // No fabricated CommandDB max/default normalization.
    const size_t count=__atomic_load_n(f.num_nodes,__ATOMIC_RELAXED);
    for (size_t k=0;k<SourceBucketCount;++k) {
        uint64_t avg=0,peak=0;
        for (size_t i=0;i<count;++i) {
            const auto &n=*f.nodes[i];const auto &nf=n.fields_;
            if (!cell(nf.buswidth,2) || !cell(nf.channels,2)) return false;
            const uint16_t buswidth=__atomic_load_n(nf.buswidth,__ATOMIC_RELAXED);
            const uint16_t channels=__atomic_load_n(nf.channels,__ATOMIC_RELAXED);
            const uint64_t denominator=uint64_t(buswidth)*channels;
            // Source two-u16 integer promotions must actually be defined.
            if (!buswidth || !denominator || denominator>INT32_MAX) return false;
            uint64_t v=bcmDiv(n.sum_avg_[k]*width,uint32_t(denominator));if (avg<v) avg=v;
            v=bcmDiv(n.max_peak_[k]*width,buswidth);if (peak<v) peak=v;
        }
        b.vote_x_[k]=bcmDiv(avg*scale,unit);b.vote_y_[k]=bcmDiv(peak*scale,unit);
    }
    if (__atomic_load_n(f.keepalive,__ATOMIC_RELAXED) || __atomic_load_n(f.keepalive_early,__ATOMIC_RELAXED)) {
        if (!cell(voter_.init_,1)) return false;
        if (__atomic_load_n(voter_.init_,__ATOMIC_RELAXED)) {
            // Original algorithm ONLY after genuine keepalive + voter-init fields.
            for (size_t k=0;k<3u;++k) {b.vote_x_[k]=16000;b.vote_y_[k]=16000;}
        } else if (!b.vote_x_[0] && !b.vote_y_[0]) {
            b.vote_x_[0]=1;b.vote_x_[1]=1;b.vote_y_[0]=1;b.vote_y_[1]=1;
        }
    }
    return true;
}
AggregateResult BcmAggregation::aggregateActualVotes()
{
    auto &d=voter_.domain_;
    if (!d.context() || !voter_.gate_) return result_;
    IORecursiveLockLock(d.gate_);IORecursiveLockLock(voter_.gate_);
    auto done=[&] {IORecursiveLockUnlock(voter_.gate_);IORecursiveLockUnlock(d.gate_);return result_;};
    if (attempted_) return done();attempted_=true;
    if (d.forward_stopped_ || !voter_.linked_ || !predecessorLocked())
        return done();
    if (voter_.pending_) {result_.assessment=AggregateAssessment::PendingProviderSet;return done();}
    voter_.pending_=this;
    for (auto *b=voter_.commit_head_;b;b=b->commit_next_) {
        if (&b->voter_!=&voter_ || !b->commit_linked_ || !bcmNodesLocked(*b) || !cell(b->fields_.enable_mask,4)) {
            d.forward_stopped_=true;result_.assessment=AggregateAssessment::RetainedUncertainty;return done();
        }
        const uint32_t mask=__atomic_load_n(b->fields_.enable_mask,__ATOMIC_RELAXED);
        if (!(mask?aggregateMaskLocked(*b,mask):aggregateNumericLocked(*b))) {
            d.forward_stopped_=true;result_.assessment=AggregateAssessment::RetainedUncertainty;return done();
        }
    }
    result_.assessment=AggregateAssessment::ActualBcmVotesNeedNativeTransport;
    return done(); // Queues/votes/pending survive;never claim RPMh/CRM/source0.
}
}
