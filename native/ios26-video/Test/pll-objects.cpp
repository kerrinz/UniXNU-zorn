/* SPDX-License-Identifier: GPL-2.0-only */
#include "../IrisPllClock26.cpp"
#include <cassert>
#include <cstring>
#include <type_traits>
#include <cstdio>
namespace ZornGen7Clock {
class NativeClockRoot {
public:
    static const ActualNativeClockInitData *init(NativeClockHardware &hw){return hw.init_;}
};
}
class ZornGen7DarwinBoardOwner {
public:
    static void test(){
        using namespace ZornGen7Clock;
        IORecursiveLock gate;ZornGen7Rpmh::NativeVddClassVote vdd;
        NativeClockFirmwareConsumer consumer{};volatile bool pm=false,sync=true;
        alignas(8) uint8_t memory[0x10000]{};
        IrisPllClock26 a(0,{memory,sizeof(memory),0},gate,vdd,consumer,pm,sync),
                       b(1,{memory,sizeof(memory),0},gate,vdd,consumer,pm,sync);
        IrisPllClock26 *objects[]={&a,&b};
        for(unsigned i=0;i<2;++i){
            auto &p=*objects[i];auto *init=NativeClockRoot::init(p.hardware_);
            assert(init==&p.init_ && init->provider==&p.fields_ && init->firmware_consumer==&consumer);
            assert(!std::strcmp(init->name.bytes,i?"video_cc_pll1":"video_cc_pll0") && init->name.extent==14);
            assert(init->ops->rate==(i?NativeRateOps::MiCodeVideoPll1LucidOle:NativeRateOps::MiCodeVideoPll0LucidOle));
            assert(init->ops->prepare==(i?NativePrepareOps::MiCodeVideoPll1LucidOle:NativePrepareOps::MiCodeVideoPll0LucidOle));
            assert(init->runtime_pm_enabled==&pm && init->provider_has_sync_state==&sync);
            assert(init->num_parents==1 && !init->flags && init->parent_data==&p.parent_);
            assert(!p.parent_.hardware && !p.parent_.global_name.bytes && !std::strcmp(p.parent_.firmware_name.bytes,"bi_tcxo"));
            assert(p.fields_.controller.mapped==memory && p.fields_.controller.bytes==sizeof(memory));
            assert(p.fields_.atomic.pll==&p.atomic_ && p.prepare_.atomic==&p.atomic_);
            assert(p.atomic_.flags==&p.flags_ && p.prepare_.fields.config==&p.config_ && !p.config_);
            assert(p.vdd_.primary==&p.primary_ && p.primary_==&vdd);
            assert(p.rate_hooks_.old_vote_primary==&p.primary_);
            assert(p.fields_.pll_rate==&p.rate_ && !p.rate_.actual_rounded_request_rate && !p.rate_.actual_reference_rate);
            assert(!p.minimum_ && p.fields_.num_vco==&p.vco_count_ && p.vco_count_==1);
        }
        a.level_=4;assert(b.level_==0);a.flags_=7;assert(b.flags_==0);
        pm=true;assert(*a.init_.runtime_pm_enabled && *b.init_.runtime_pm_enabled);
        sync=false;assert(!*a.init_.provider_has_sync_state);
        for(auto v:memory)assert(v==0);
        static_assert(!std::is_copy_constructible<IrisPllClock26>::value);
    }
};
int main(){ZornGen7DarwinBoardOwner::test();puts("PASS PLL objects: actual native declarations, stable hardware/init aliases, distinct fields/shared real class, live PM metadata and no MMIO");}
