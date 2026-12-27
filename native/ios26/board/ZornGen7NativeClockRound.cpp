/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7NativeClockRound.h"
#include "ZornGen7HubReadOnlyDivider.h"
#include "ZornGen7NativeClockRegistry.h"
namespace ZornGen7Clock {
namespace {
uint64_t clampRate(uint64_t value,uint64_t lo,uint64_t hi) {const uint64_t lower=value>lo?value:lo;return lower<hi?lower:hi;} // Exact min(max(value,lo),hi),including actual conflicting forwarded ranges.
uint64_t pllRound(uint64_t rate,uint64_t parent)
{
    const uint32_t l=uint32_t(rate/parent);const uint64_t rem=rate%parent;
    if (!rem) return rate;
    const uint64_t a=(rem<<16u)/parent;
    const uint64_t raw=parent*uint64_t(l)+((parent*a)>>16u);
    return ((raw+999u)/1000u)*1000u; // Exact source alpha_pll_calc_rate roundup,not assumed reference frequency.
}
bool postdivNonParent(uint64_t parent,uint64_t rate,uint64_t &out)
{
    if (!rate) rate=1;const uint32_t base=uint32_t(rate);if (!base) return false;
    const int32_t raw_up=int32_t(uint32_t((parent+rate-1u)/uint64_t(base)));
    const int32_t raw_down=int32_t(uint32_t(parent/rate));
    // _round_up_table only row{1,2};unrepresentable signed subtractions below
    // stop unknown before source UB. Integer limits are not clock limits.
    const uint32_t up=uint32_t(raw_up)<=2u?2u:uint32_t(INT32_MAX);
    if (uint32_t(raw_down)>=2u && raw_down<INT32_MIN+2) return false;
    const uint32_t down=2u;
    const uint64_t up_rate=(parent+uint64_t(up)-1u)/uint64_t(up),down_rate=(parent+1u)/2u;
    uint32_t selected=(rate-up_rate)<=(down_rate-rate)?up:down;
    if (!selected) selected=1u;if (selected>2u) selected=2u;
    out=(parent+uint64_t(selected)-1u)/uint64_t(selected);return true;
}
bool sourceAbs(uint64_t bits,uint64_t &magnitude)
{
    constexpr uint64_t sign=uint64_t(1)<<63;if (bits==sign) return false; // Exact signed-long abs undefined at LONG_MIN.
    magnitude=(bits&sign)?uint64_t(0)-bits:bits;return true;
}
}
NativeClockRound::NativeClockRound(const ActualClockRoundFields &fields,NativeRateOps ops,HubReadOnlyDivider *divider):fields_(fields),ops_(ops),divider_(divider){}
bool NativeClockRound::cell(const volatile void *p,size_t width)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(width-1u)) && at<=UINTPTR_MAX-(width-1u);}
bool NativeClockRound::span(const void *p,size_t n,size_t width,size_t alignment)
{const uintptr_t at=reinterpret_cast<uintptr_t>(p);return at && !(at&(alignment-1u)) && n && n<=SIZE_MAX/width && n*width-1u<=UINTPTR_MAX-at;}
bool NativeClockRound::boundaries(uint64_t &lo,uint64_t &hi) const
{
    const auto &f=fields_;if (!cell(f.min_rate,8) || !cell(f.max_rate,8) || !cell(f.users,8)) return false;
    lo=__atomic_load_n(f.min_rate,__ATOMIC_RELAXED);hi=__atomic_load_n(f.max_rate,__ATOMIC_RELAXED);
    for (auto *p=*f.users;p;p=p->next) if (p->min_rate>lo) lo=p->min_rate;
    for (auto *p=*f.users;p;p=p->next) if (p->max_rate<hi) hi=p->max_rate;
    return true; // Source boundary intersection itself does not reject conflicting ranges.
}
bool NativeClockRound::effectiveRate(uint64_t &rate) const
{
    const auto &f=fields_;if (!cell(f.num_parents,1)) return false;
    if (__atomic_load_n(f.num_parents,__ATOMIC_RELAXED)) {
        if (!cell(f.parent,8)) return false;
        if (!*f.parent) {rate=0;return true;}
    }
    if (!cell(f.rate,8)) return false;rate=__atomic_load_n(f.rate,__ATOMIC_RELAXED);return true;
}
ClockRoundResult NativeClockRound::roundCore(IORecursiveLock *gate,uint64_t requested,bool forwarded,uint64_t old_min,uint64_t old_max)
{
    ClockRoundResult out{};const auto &f=fields_;if (!gate || f.prepare_gate!=gate || visiting_) return out;
    visiting_=true;last_best_parent_=nullptr;
    auto finish=[&](ClockRoundResult result) {visiting_=false;return result;};
    auto returned=[&](int32_t raw,uint64_t rate) {
        out.assessment=ClockRoundAssessment::SourceReturned;out.source_return_available=true;out.source_return=raw;
        out.rounded_rate_available=raw==0;out.rounded_rate=rate;return finish(out);
    };
    uint64_t lo,hi;if (!boundaries(lo,hi) || !cell(f.parent,8)) return finish(out);
    if (forwarded) {if (lo<old_min) lo=old_min;if (hi>old_max) hi=old_max;}
    NativeClockRound *parent=*f.parent;
    if (parent) {
        if (parent->fields_.prepare_gate!=gate || !cell(parent->fields_.rate,8)) return finish(out);
        out.best_parent_rate=__atomic_load_n(parent->fields_.rate,__ATOMIC_RELAXED);
    }
    last_best_parent_=parent;
    const bool provider=ops_==NativeRateOps::MiCodePineappleBiTcxoFactor || nativeRcg(ops_) || ops_==NativeRateOps::MiCodePineappleHubReadOnlyDiv || (ops_==NativeRateOps::MiCodePineapplePll1LucidOle || ops_==NativeRateOps::MiCodePineapplePll0LucidOle) || (ops_==NativeRateOps::MiCodeGccFixedGpll0 || nativeAoFixedPll(ops_)) || ops_==NativeRateOps::MiCodeGccGpll0PostDiv;
    if (ops_==NativeRateOps::Unknown) return finish(out);
    if (!provider) {
        if (!cell(f.flags,8)) return finish(out);
        if (__atomic_load_n(f.flags,__ATOMIC_RELAXED)&(uint64_t(1)<<2)) {
            if (!parent) {out.best_parent_rate=0;return returned(0,0);} // Source round_core(NULL) forward.
            auto next=parent->roundCore(gate,requested,true,lo,hi);
            if (!next.source_return_available) return finish(next);
            if (next.source_return) return finish(next);
            out=next;out.best_parent_rate=next.rounded_rate;return returned(0,next.rounded_rate);
        }
        if (!cell(f.rate,8)) return finish(out);return returned(0,__atomic_load_n(f.rate,__ATOMIC_RELAXED));
    }
    uint64_t rate=(!lo && !hi)?requested:clampRate(requested,lo,hi);
    if (!cell(f.protect_count,4)) return finish(out);
    if (__atomic_load_n(f.protect_count,__ATOMIC_RELAXED)) {
        if (!cell(f.rate,8)) return finish(out);return returned(0,__atomic_load_n(f.rate,__ATOMIC_RELAXED));
    }
    if(ops_==NativeRateOps::MiCodePineappleBiTcxoFactor) {
        // These exact macro instances have flags0, mult1/div2. No parent round,
        // rate selection or native clock query is invented.
        const uint64_t actual=out.best_parent_rate/2u;
        out.provider_callback_bits_available=true;out.provider_callback_bits=actual;return returned(0,actual);
    }
    if (ops_==NativeRateOps::MiCodeGccGpll0PostDiv) {
        if (!cell(f.flags,8)) return finish(out);const uint64_t normalized=rate?rate:1u;uint64_t rounded;
        if (!(__atomic_load_n(f.flags,__ATOMIC_RELAXED)&(uint64_t(1)<<2))) {
            if (!postdivNonParent(out.best_parent_rate,normalized,rounded)) return finish(out);
        } else {
            if (!parent) return finish(out); // Source clk_hw_round_rate dereferences parent;no fabricated EINVAL.
            auto parentRound=[&](uint64_t operand,uint64_t &actual) {
                const auto next=parent->roundCore(gate,operand,false,0,0);
                if (!next.source_return_available || (next.provider_callback_bits_available && int64_t(next.provider_callback_bits)<0)) {out=next;return false;}
                if (next.wrapped_parent_return_available) {out.wrapped_parent_return_available=true;out.wrapped_parent_return=next.wrapped_parent_return;}
                if (next.source_return) {out.wrapped_parent_return_available=true;out.wrapped_parent_return=next.source_return;actual=0;} else actual=next.rounded_rate;
                return true; // Exact clk_hw_round_rate int-error->0 wrapper with raw error retained.
            };
            bool best=false; // _get_maxdiv table=2,_next_div0=2;next after2 is INT_MAX and ends this loop.
            if (UINT64_MAX/normalized>=2u) {
                const uint64_t operand=normalized*2u;
                if (operand==out.best_parent_rate) best=true; // Original ideal-case early divider return,before parent call.
                else {
                    uint64_t actual;if (!parentRound(operand,actual)) return finish(out);
                    const uint64_t now=(actual+1u)/2u;uint64_t delta,best_delta;
                    if (!sourceAbs(normalized-now,delta) || !sourceAbs(normalized,best_delta)) return finish(out);
                    if (delta<best_delta) {best=true;out.best_parent_rate=actual;}
                }
            }
            if (!best) {uint64_t actual;if (!parentRound(1u,actual)) return finish(out);out.best_parent_rate=actual;}
            rounded=(out.best_parent_rate+1u)/2u;
        }
        out.provider_callback_bits_available=true;out.provider_callback_bits=rounded;
        if (int64_t(rounded)<0) return returned(int32_t(int64_t(rounded)),rate);
        return returned(0,rounded); // Table arithmetic only;actual recalc/set still consumes real USER_CTL.
    }
    if (ops_==NativeRateOps::MiCodePineappleHubReadOnlyDiv) {
        if (!divider_ || !cell(f.flags,8)) return finish(out);
        const auto read=divider_->readWithActualHeldGate(gate);if (!read.source_value_available) return finish(out);
        const uint32_t div=read.source_value+1u; // Exact NULL-table/no-special-flags _get_div,val is4bits.
        if (__atomic_load_n(f.flags,__ATOMIC_RELAXED)&(uint64_t(1)<<2)) {
            if (!parent) return returned(-22,rate); // Exact divider_ro_determine_rate NULL best_parent_hw.
            auto next=parent->roundCore(gate,rate*uint64_t(div),false,0,0);
            if (!next.source_return_available || (next.provider_callback_bits_available && int64_t(next.provider_callback_bits)<0)) return finish(next);
            if (next.wrapped_parent_return_available) {out.wrapped_parent_return_available=true;out.wrapped_parent_return=next.wrapped_parent_return;}
            if (next.source_return) {out.wrapped_parent_return_available=true;out.wrapped_parent_return=next.source_return;out.best_parent_rate=0;}
            else out.best_parent_rate=next.rounded_rate;
        }
        const uint64_t rounded=(out.best_parent_rate+uint64_t(div-1u))/uint64_t(div); // Exact DIV_ROUND_UP_ULL unsigned-add domain.
        out.provider_callback_bits_available=true;out.provider_callback_bits=rounded;
        if (int64_t(rounded)<0) return returned(int32_t(int64_t(rounded)),rate);
        return returned(0,rounded);
    }
    if ((ops_==NativeRateOps::MiCodePineapplePll1LucidOle || ops_==NativeRateOps::MiCodePineapplePll0LucidOle) || (ops_==NativeRateOps::MiCodeGccFixedGpll0 || nativeAoFixedPll(ops_))) {
        if (!cell(f.pll_min_supported,8)) return finish(out);
        const uint64_t minimum=__atomic_load_n(f.pll_min_supported,__ATOMIC_RELAXED);uint64_t rounded;
        if (rate<minimum) rounded=minimum;
        else {
            const uint64_t reference=out.best_parent_rate;if (!reference || reference>UINT32_MAX) return finish(out); // Actual source do_div base domain.
            rounded=pllRound(rate,reference);
            if (!cell(f.pll_vco,8)) return finish(out);
            const auto *vco=*f.pll_vco;
            if (vco) {
                if (!cell(f.num_vco,8)) return finish(out);const size_t n=__atomic_load_n(f.num_vco,__ATOMIC_RELAXED);
                if (!n || n>f.vco_capacity || !span(vco,n,sizeof(NativePllVcoRange),alignof(NativePllVcoRange))) return finish(out);
                bool found=false;for (size_t i=0;i<n;++i) if (rounded>=vco[i].min_rate && rounded<=vco[i].max_rate) {found=true;break;}
                if (!found) rounded=clampRate(rounded,vco[0].min_rate,vco[n-1u].max_rate);
            }
        }
        out.provider_callback_bits_available=true;out.provider_callback_bits=rounded;
        const int64_t signed_callback=int64_t(rounded);
        if (signed_callback<0) return returned(int32_t(signed_callback),rate); // Preserve source long->int return and unchanged req on that branch.
        return returned(0,rounded);
    }
    const auto *source=rcgSourceData(nativeRcgSource(ops_));
    if (!source) return finish(out);const RcgRateRow *row=&source->rates[source->rate_count-1u];
    for (size_t i=0;i<source->rate_count;++i) if (rate<=source->rates[i].frequency) {row=&source->rates[i];break;}
    size_t index=0;bool found=false;for (;index<source->parent_count;++index) if (source->parents[index].source==row->source) {found=true;break;}
    if (!found || !cell(f.flags,8) || !cell(f.num_parents,1)) return finish(out);
    const uint8_t n=__atomic_load_n(f.num_parents,__ATOMIC_RELAXED);
    if (size_t(n)!=source->parent_count || size_t(n)>f.parents_capacity || !span(f.parents_by_index,n,sizeof(NativeClockRound *),alignof(NativeClockRound *))) return finish(out);
    NativeClockRound *selected=nullptr;
    if (!registry_ || !registry_->roundParent(*this,uint8_t(index),selected)) return finish(out);
    if (!selected) return returned(-22,rate); // Only ACTUAL completed native getter NULL follows original source EINVAL,not an unfilled cache/unknown FW route.
    if (selected->fields_.prepare_gate!=gate) return finish(out);
    uint64_t parent_request;
    if (__atomic_load_n(f.flags,__ATOMIC_RELAXED)&(uint64_t(1)<<2)) {
        parent_request=row->frequency;if (row->pre_div) {if (!parent_request) parent_request=rate;parent_request/=2u;parent_request*=uint64_t(row->pre_div)+1u;}
    } else if (!selected->effectiveRate(parent_request)) return finish(out);
    auto next=selected->roundCore(gate,parent_request,false,0,0);
    if (!next.source_return_available) return finish(next);
    last_best_parent_=selected;
    if (next.wrapped_parent_return_available) {out.wrapped_parent_return_available=true;out.wrapped_parent_return=next.wrapped_parent_return;}
    if (next.provider_callback_bits_available) {out.provider_callback_bits_available=true;out.provider_callback_bits=next.provider_callback_bits;}
    if (next.source_return) {out.wrapped_parent_return_available=true;out.wrapped_parent_return=next.source_return;out.best_parent_rate=0;} // Exact clk_hw_round_rate wrapper with raw return retained.
    else out.best_parent_rate=next.rounded_rate;
    return returned(0,row->frequency); // Source fixed src_freq=0 table,not full clock setter/physical rate.
}
ClockRoundResult NativeClockRound::roundWithActualHeldGate(IORecursiveLock *gate,uint64_t requested)
{if (!gate || !IORecursiveLockHaveLock(gate)) return {};return roundCore(gate,requested,false,0,0);}
ClockRoundResult NativeClockRound::roundActual(uint64_t requested)
{
    ClockRoundResult out{};constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if ((__builtin_arm_rsr64("DAIF")&aif)!=0) {out.assessment=ClockRoundAssessment::IrqContextUnavailable;return out;}
    if (!fields_.prepare_gate) return out;
    IORecursiveLockLock(fields_.prepare_gate);out=roundWithActualHeldGate(fields_.prepare_gate,requested);IORecursiveLockUnlock(fields_.prepare_gate);return out;
}
static_assert(sizeof(unsigned long)==8 && sizeof(long)==8 && sizeof(int)==4,"Actual native/source LP64 rate ABI");
}
