/* SPDX-License-Identifier: GPL-2.0-only */
#include "../IrisRcgClock26.cpp"
#include <cassert>
#include <cstring>
#include <cstdio>
#include <type_traits>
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
        IORecursiveLock gate;ZornGen7Rpmh::NativeVddClassVote mmcx,mxc;
        NativeClockHardware pll0(nullptr),pll1(nullptr);NativeClockFirmwareConsumer consumer{};
        volatile bool pm=false,sync=true;alignas(8) uint8_t memory[0x10000]{};
        IrisRcgClock26 a(0,{memory,sizeof(memory),0},gate,mmcx,mxc,pll0,pll1,consumer,pm,sync),
            b(1,{memory,sizeof(memory),0},gate,mmcx,mxc,pll0,pll1,consumer,pm,sync),
            c(2,{memory,sizeof(memory),0},gate,mmcx,mxc,pll0,pll1,consumer,pm,sync),
            d(3,{memory,sizeof(memory),0},gate,mmcx,mxc,pll0,pll1,consumer,pm,sync),
            e(4,{memory,sizeof(memory),0},gate,mmcx,mxc,pll0,pll1,consumer,pm,sync);
        IrisRcgClock26 *objects[]={&a,&b,&c,&d,&e};
        const char *names[]={"video_cc_ahb_clk_src","video_cc_mvs0_clk_src","video_cc_mvs1_clk_src","video_cc_sleep_clk_src","video_cc_xo_clk_src"};
        for(unsigned i=0;i<5;++i){
            auto &p=*objects[i];auto *init=NativeClockRoot::init(p.hardware_);bool mvs=i==1 || i==2;
            assert(init==&p.init_ && init->provider==&p.fields_ && init->firmware_consumer==&consumer);
            assert(!std::strcmp(init->name.bytes,names[i]) && init->name.extent==std::strlen(names[i])+1);
            assert(init->runtime_pm_enabled==&pm && init->provider_has_sync_state==&sync && init->flags==4);
            assert(init->num_parents==(mvs?2:1) && init->parent_data_capacity==init->num_parents && init->parent_data==p.parents_);
            assert(!init->parent_names && !init->parent_hws);
            assert(p.fields_.controller.mapped==memory && p.fields_.controller.bytes==sizeof(memory));
            assert(p.fields_.atomic.rcg==&p.atomic_ && p.fields_.rcg_rate==&p.rate_);
            assert(!p.rate_.actual_determined_request_rate && !p.rate_.actual_prepared);
            assert(p.rate_.actual_current_frequency==&p.current_ && p.rate_.actual_configured_frequency==&p.configured_);
            assert(p.atomic_.state.actual_current_frequency==&p.current_ && p.atomic_.state.actual_configured_frequency==&p.configured_);
            assert(!p.current_ && !p.configured_ && !p.level_);
            assert(p.fields_.vdd==&p.vdd_ && p.fields_.rate_hooks==&p.rate_hooks_);
            assert(p.vdd_.primary==&p.primary_ && p.rate_hooks_.old_vote_primary==&p.primary_);
            assert(!p.parents_[0].hardware && !p.parents_[0].global_name.bytes);
            assert(!std::strcmp(p.parents_[0].firmware_name.bytes,mvs?"bi_tcxo":i==3?"sleep_clk":"bi_tcxo_ao"));
            if(mvs){
                assert(p.class_count_==2 && p.classes_[0]==&mmcx && p.classes_[1]==&mxc && !p.primary_);
                assert(p.parents_[1].hardware==(i==1?&pll0:&pll1) && !p.parents_[1].firmware_name.bytes);
                assert(p.rate_count_==11 && p.rate_max_);
            } else {
                assert(!p.class_count_ && !p.classes_[0] && !p.classes_[1]);
                assert(p.primary_==(i==3?&mmcx:nullptr) && p.rate_count_==(i==3?11:0));
                assert(bool(p.rate_max_)==(i==3));
            }
            p.current_=uint64_t(i)+1;p.configured_=uint64_t(i)+10;p.level_=int32_t(i);
        }
        for(unsigned i=0;i<5;++i)assert(objects[i]->current_==i+1 && objects[i]->configured_==i+10 && objects[i]->level_==int32_t(i));
        pm=true;sync=false;for(auto *p:objects)assert(*p->init_.runtime_pm_enabled && !*p->init_.provider_has_sync_state);
        for(auto v:memory)assert(v==0);
        static_assert(!std::is_copy_constructible<IrisRcgClock26>::value);
    }
};
int main(){ZornGen7DarwinBoardOwner::test();puts("PASS video RCG objects: real declarations, parent/class identities, independent live state, NULL table paths and no MMIO");}
