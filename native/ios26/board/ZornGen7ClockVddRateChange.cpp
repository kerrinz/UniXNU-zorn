/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7ClockVddRateChange.h"
namespace ZornGen7Rpmh {
namespace {
bool cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
bool span(const void *p,size_t n,size_t width,size_t alignment)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(alignment-1u)) && n && n<=SIZE_MAX/width && n*width-1u<=UINTPTR_MAX-at;}
}
ClockVddRateChange::ClockVddRateChange(const ActualClockVddRateFields &fields,ZornGen7Clock::NativeRateOps ops):fields_(fields),ops_(ops){}
bool ClockVddRateChange::pairedClasses(int32_t classes) const
{
    if (classes<0) return false;const auto &f=fields_;const auto &v=f.vote;IOLock *global=nullptr;
    auto pair=[&](NativeVddClassVote *add,NativeVddClassVote *remove) {
        if (!add || !remove || !add->lock_ || add->lock_!=remove->lock_ || static_cast<const void *>(add->lock_)==v.ccf_prepare_lock) return false;
        if (global && add->lock_!=global) return false;global=add->lock_;
        const auto &a=add->fields_;const auto &b=remove->fields_;
        return a.num_levels==b.num_levels && a.num_regulators==b.num_regulators && a.current_level==b.current_level &&
            a.level_votes==b.level_votes && a.votes_capacity==b.votes_capacity && a.values==b.values && a.values_capacity==b.values_capacity &&
            a.rails==b.rails && a.rails_capacity==b.rails_capacity; // Same actual source rail array on add/remove,not phase-specific actors.
    };
    for (uint32_t i=0;i<uint32_t(classes);++i) {
        if (!pair(v.classes[i],f.old_vote_classes[i])) return false;
        // Actual canonical records can repeat/alias;each add/remove retains source order.
    }
    if ((*v.primary==nullptr)!=(*f.old_vote_primary==nullptr)) return false;
    if (*v.primary) {
        if (!pair(*v.primary,*f.old_vote_primary)) return false;
        // Canonical primary/class alias does not consume a one-shot actor.
    }
    return true; // Storage identity is necessary,never actual native owner/lifetime proof.
}
bool ClockVddRateChange::voteClasses(int32_t classes,int32_t level,bool add)
{
    const auto &f=fields_;const auto &v=f.vote;
    auto apply=[&](NativeVddClassVote &operation) {
        result_.last_class=operation.changeActualVote(level,add);
        if (!result_.last_class.forward_return_available) {result_.assessment=ClockVddRateAssessment::NativeClassUnavailable;return false;}
        if (result_.last_class.forward_return) {
            if (add) {result_.assessment=ClockVddRateAssessment::SourceReturned;result_.source_return_available=true;result_.source_return=result_.last_class.forward_return;}
            else result_.assessment=ClockVddRateAssessment::OldVoteErrorRetained; // Original wrapper ignored this raw return;no fake final errno or0.
            return false;
        }
        return true;
    };
    for (int32_t i=0;i<classes;++i) if (!apply(*(add?v.classes[i]:f.old_vote_classes[i]))) return false;
    NativeVddClassVote *primary=add?*v.primary:*f.old_vote_primary;
    return !primary || apply(*primary);
}
ClockVddRateResult ClockVddRateChange::preFromActualNewRate() {return change(true,false);}
ClockVddRateResult ClockVddRateChange::postFromActualCurrentRate() {return change(false,false);}
ClockVddRateResult ClockVddRateChange::changeWithActualHeldGate(IORecursiveLock *gate,bool before)
{if (!gate || gate!=fields_.vote.ccf_prepare_lock || !IORecursiveLockHaveLock(gate)) return {};return change(before,true);}
ClockVddRateResult ClockVddRateChange::change(bool before,bool caller_holds_gate)
{
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if ((__builtin_arm_rsr64("DAIF")&aif)!=0 || attempted_) return {};attempted_=true;
    const auto &f=fields_;const auto &v=f.vote;
    const bool no_vdd_table_branch=ops_==ZornGen7Clock::NativeRateOps::MiCodeGpuSmmuBranch2 || ops_==ZornGen7Clock::NativeRateOps::MiCodePineappleCxoBranch2;
    if (!v.ccf_prepare_lock || (!no_vdd_table_branch && ops_!=ZornGen7Clock::NativeRateOps::MiCodePineappleGmuRcg2 && ops_!=ZornGen7Clock::NativeRateOps::MiCodePineappleHubRcg2 && ops_!=ZornGen7Clock::NativeRateOps::MiCodeGccCpussUbwcpRcg2 && ops_!=ZornGen7Clock::NativeRateOps::MiCodeGccGpuGpll0Main && ops_!=ZornGen7Clock::NativeRateOps::MiCodeGccGpuGpll0Div &&
        ops_!=ZornGen7Clock::NativeRateOps::MiCodePineapplePll0LucidOle && ops_!=ZornGen7Clock::NativeRateOps::MiCodePineapplePll1LucidOle && ops_!=ZornGen7Clock::NativeRateOps::MiCodeGccFixedGpll0 && !ZornGen7Clock::nativeAoFixedPll(ops_))) return result_;
    if (!caller_holds_gate) IORecursiveLockLock(v.ccf_prepare_lock);
    auto finish=[&] {const ClockVddRateResult saved=result_;if (!caller_holds_gate) IORecursiveLockUnlock(v.ccf_prepare_lock);return saved;};
    auto returned=[&](int32_t raw) {result_.assessment=ClockVddRateAssessment::SourceReturned;result_.source_return_available=true;result_.source_return=raw;};
    if (!cell(v.rate_max,8)) return finish();const uint64_t *table=*v.rate_max;
    if (!table) {returned(0);return finish();}
    if (no_vdd_table_branch) return finish(); // The four exact descriptors have no VDD table.
    const volatile uint64_t *rate_cell=before?f.new_rate:v.actual_current_ccf_rate;
    if (!cell(rate_cell,8) || !cell(v.num_rate_max,4) || !cell(v.vdd_level,4)) return finish();
    const uint64_t rate=__atomic_load_n(rate_cell,__ATOMIC_RELAXED);const int32_t n=*v.num_rate_max,old_level=*v.vdd_level;
    if (!n) {returned(-61);return finish();}
    if (n<0 || size_t(n)>v.rate_max_capacity || !span(table,size_t(n),8,8)) return finish();
    int32_t level=0;for (;level<n;++level) if ((rate+500u)/1000u<=(table[level]+500u)/1000u && table[level]>0) break;
    if (level==n) {returned(-22);return finish();}
    if ((before && level<=old_level) || (!before && level>=old_level)) {returned(0);return finish();}
    if (!cell(f.prepare_count,4)) return finish();
    if (__atomic_load_n(f.prepare_count,__ATOMIC_RELAXED)) {
        if (!cell(v.num_classes,4) || !cell(v.primary,8) || !cell(f.old_vote_primary,8)) return finish();
        const int32_t classes=*v.num_classes;
        if (classes<0 || size_t(classes)>v.classes_capacity || size_t(classes)>f.old_vote_classes_capacity ||
            (classes && (!span(v.classes,size_t(classes),sizeof(NativeVddClassVote *),alignof(NativeVddClassVote *)) ||
            !span(f.old_vote_classes,size_t(classes),sizeof(NativeVddClassVote *),alignof(NativeVddClassVote *)))) || !pairedClasses(classes)) return finish();
        if (!voteClasses(classes,level,true)) return finish();result_.new_vote_returned=true;
        if (!voteClasses(classes,old_level,false)) return finish();result_.old_vote_returned=true;
    }
    *v.vdd_level=level;result_.vdd_level_published=true;returned(0);return finish();
}
static_assert(sizeof(unsigned long)==8 && sizeof(int)==4,"Pinned source and selected native widths");
}
