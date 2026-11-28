/* SPDX-License-Identifier: GPL-2.0-only */
#include "../NativeOwnedVddSupply.cpp"
#include <cstdio>
#include <type_traits>
namespace MmcxTest {State state;}
namespace ZornGen7Rpmh {
NativeOwnedArcEnable::Frame::Frame(NativeOwnedArcCore &c,NativeCoreConsumer &u,NativeCommandCache &cache,NativeReservation &r):
    core(c),consumer(u),operation(c.voltage_,c.enable_,&u,c.supplier_.arc,&c.supplier_.voter,cache,r,c.notifiers_){}
NativeOwnedArcEnable::NativeOwnedArcEnable(NativeOwnedArcCore &c,NativeCoreConsumer &u,NativeCommandCache &cache,NativeReservation &r,IORecursiveLock *gate):
    root_(c),consumer_(u),cache_(cache),reservation_(r),startup_(gate){}
bool NativeOwnedArcEnable::prepareActualHeldStartup(){
    auto &s=MmcxTest::state;++s.prepareCalls;assert(startup_->held && !prepared_);
    if(!s.prepared)return false;
    frames_[0]=::new(slots_[0].bytes) Frame(root_,consumer_,cache_,reservation_);
    frames_[1]=::new(slots_[1].bytes) Frame(*root_.supply_,root_.supply_consumer_,cache_,reservation_);
    locks_[0]=&root_.dependent_;locks_[1]=&root_.supply_->dependent_;
    count_=2;prepared_=true;return true;
}
OwnedSupplyEnableResult NativeOwnedArcEnable::enableActual(){
    auto &s=MmcxTest::state;++s.enableCalls;
    assert(!startup_->held && prepared_ && !attempted_ && count_==2);attempted_=true;
    assert(frames_[0]==reinterpret_cast<Frame *>(slots_[0].bytes));
    assert(&frames_[0]->core==&root_ && &frames_[0]->consumer==&consumer_);
    assert(frames_[1]==reinterpret_cast<Frame *>(slots_[1].bytes));
    assert(&frames_[1]->core==root_.supply_ && &frames_[1]->consumer==&root_.supply_consumer_);
    assert(locks_[0]==&root_.dependent_ && locks_[1]==&root_.supply_->dependent_);
    for(auto p:s.actors)assert(p!=this);s.actors.push_back(this);
    result_.source_return_available=s.returned;result_.source_return=s.raw;
    result_.last={true,77,200+s.enableCalls};return result_;
}
OwnedSupplyDisableResult NativeOwnedArcEnable::disableActual(UncoupledArcCoreDisable *const *ops,size_t count){
    auto &s=MmcxTest::state;++s.disableCalls;assert(count==count_ && attempted_ && !startup_->held);
    for(size_t i=0;i<count;++i)assert(ops[i] && ops[i]->voltage==&frames_[i]->core.voltage_ && ops[i]->consumer==&frames_[i]->consumer);
    OwnedSupplyDisableResult r{};r.source_return_available=s.returned;r.source_return=s.raw;r.last={true,88,300+s.disableCalls};return r;
}
NativeOwnedArcVoltage::NativeOwnedArcVoltage(NativeOwnedArcEnable &d,NativeCommandCache &cache,NativeReservation &r):
    dependencies_(d),operation_(d.root_.voltage_,&d.consumer_,d.root_.supplier_.arc,&d.root_.supplier_.voter,cache,r,d.root_.notifiers_){}
OwnedSupplyVoltageResult NativeOwnedArcVoltage::setActualRange(int32_t low,int32_t high){
    auto &s=MmcxTest::state;++s.voltageCalls;s.low=low;s.high=high;
    assert(!dependencies_.startup_->held && dependencies_.prepared_ && !attempted_);attempted_=true;
    for(auto p:s.actors)assert(p!=this);s.actors.push_back(this);
    result_.source_return_available=s.returned;result_.source_return=s.raw;result_.last={true,66,100+s.voltageCalls};return result_;
}
}
class ZornGen7DarwinBoardOwner {
public:
    static void test(){
        using namespace ZornGen7Rpmh;auto &state=MmcxTest::state;
        for(unsigned scenario=0;scenario<13;++scenario) {
            state={};IORecursiveLock gate;NativeOwnedArcCore parent,core;core.supply_=&parent;
            NativeCoreConsumer consumer{1};NativeCommandCache cache;NativeReservation reservation;
            NativeOwnedVddSupply supply(core,consumer,cache,reservation,&gate);
            NativeVddRail rail;
            rail.supplied_=&supply;
            CoreVoltageResult v{};CoreEnableResult e{};CoreDisableResult d{};
            assert(!supply.voltageActual(48,100,v) && !supply.enableActual(e) && !supply.disableActual(d));
            state.prepared=scenario!=1;gate.held=true;assert(supply.prepareActualHeldStartup()==state.prepared);gate.held=false;
            if(scenario==1){assert(!supply.enableActual(e) && supply.retained_);continue;}
            if(scenario==2){state.daif=0x80;assert(!supply.voltageActual(48,100,v));state.daif=0;}
            if(scenario==3){gate.held=true;assert(!supply.voltageActual(48,100,v));gate.held=false;}
            assert(!supply.disableActual(d));
            if(scenario==4)state.failAllocation=1;
            if(scenario==5)state.returned=false;
            if(scenario==6)state.raw=-5;
            bool ran=rail.suppliedVoltage(48,INT32_MAX,v);
            if(scenario==4){assert(!ran && supply.retained_);continue;}
            assert(ran && v.source_return_available==state.returned && v.source_return==state.raw && v.tag==101);
            assert(state.low==48 && state.high==INT32_MAX);
            if(scenario==5 || scenario==6){assert(supply.retained_ && !supply.enableActual(e));}
            else {
                if(scenario==7)state.failAllocation=state.allocations+1;
                if(scenario==8)state.returned=false;
                if(scenario==9)state.raw=-22;
                ran=rail.suppliedEnable(e);
                if(scenario==7)assert(!ran && supply.retained_);
                else {
                    assert(ran && e.source_return_available==state.returned && e.source_return==state.raw && e.tag==201);
                    if(scenario==8 || scenario==9)assert(supply.retained_ && !supply.disableActual(d));
                    else {
                        if(scenario==10)state.failAllocation=state.allocations+1;
                        if(scenario==11)state.returned=false;
                        if(scenario==12)state.raw=-16;
                        ran=rail.suppliedDisable(d);
                        if(scenario==10)assert(!ran && supply.retained_);
                        else {
                            assert(ran && d.source_return_available==state.returned && d.source_return==state.raw && d.tag==301);
                            if(scenario==11 || scenario==12)assert(supply.retained_ && supply.active_);
                            else {
                                assert(!supply.active_ && !supply.retained_ && !supply.disableActual(d));
                                for(unsigned cycle=0;cycle<3;++cycle){
                                    assert(supply.voltageActual(128,INT32_MAX,v));assert(supply.enableActual(e));assert(supply.disableActual(d));
                                }
                                // Preserve source reference counts if it legitimately enables twice.
                                assert(supply.enableActual(e) && supply.enableActual(e));
                                auto *last=supply.active_;assert(last->active_previous);
                                assert(supply.disableActual(d) && supply.active_==last->active_previous);
                                assert(supply.disableActual(d) && !supply.active_);
                            }
                        }
                    }
                }
            }
            if(supply.retained_){
                auto calls=state.voltageCalls+state.enableCalls+state.disableCalls;
                assert(!supply.voltageActual(128,INT32_MAX,v) && !supply.enableActual(e) && !supply.disableActual(d));
                assert(calls==state.voltageCalls+state.enableCalls+state.disableCalls);
            }
            // Fixture-only cleanup after all synthetic actors are inaccessible;
            // never a claim that real IRQ-visible requests may be freed here.
            for(auto p:state.memory)std::free(p);state.memory.clear();
        }
        static_assert(!std::is_copy_constructible<NativeOwnedVddSupply>::value);
    }
};
int main(){ZornGen7DarwinBoardOwner::test();puts("PASS supplied VDD: actual owner code, fresh requests, retained failures, raw aggregate results, dependency identities, repeated normal periods and reference counts");}
