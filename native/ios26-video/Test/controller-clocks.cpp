/* SPDX-License-Identifier: GPL-2.0-only */
#include "resource-fixture.h"
#include "ZornGen7NativeClockRoot.h"
#include <cstdio>
struct IOSimpleLock {};
void IORecursiveLockLock(IORecursiveLock *p){assert(!p->held);p->held=true;}
void IORecursiveLockUnlock(IORecursiveLock *p){assert(p->held);p->held=false;}
bool IORecursiveLockHaveLock(IORecursiveLock *p){return p->held;}
#define __builtin_arm_rsr64(reg) 0ULL
#include "ProviderNamespace.inc"
#include "ControllerClockNode.h"
#undef __builtin_arm_rsr64

namespace ZornGen7Clock {
enum class Fault {None,WrongProvider,Prepare,UnknownRead,ReadOff,Release,RateRefused,RatePartial,RateUnknown,RateZero};
static Fault fault;
static unsigned failGate;
static std::string trace;
struct NativeCcfPrepareNode {unsigned id;int refs=1;}; // one independent peer
struct NativeCcfBulkSlot {
    NativeCcfPrepareNode *const *node;
    NativeCcfBulkSlot(IORecursiveLock *,IOSimpleLock *,NativeCcfPrepareNode *const *p):node(p){}
};
struct ActualCcfBulkFields {int32_t *count;NativeCcfBulkSlot *slot;size_t capacity;};
enum class CcfBulkAssessment {Unknown,SourceReturned};
enum class CcfBulkReleaseAssessment {Unknown,SourceVoidReturned};
struct CcfBulkResult {CcfBulkAssessment assessment;bool source_return_available;int32_t source_return;int prepare_entries_returned,enable_entries_returned;};
struct CcfBulkReleaseResult {CcfBulkReleaseAssessment assessment;int disable_entries_returned,unprepare_entries_returned;};
class NativeCcfBulk {
    ActualCcfBulkFields fields;
    bool used=false;
public:
    explicit NativeCcfBulk(ActualCcfBulkFields f):fields(f){}
    CcfBulkResult prepareEnableActual(){
        auto &n=**fields.slot->node;assert(*fields.count==1 && fields.capacity==1 && !used);
        used=true;trace+="AMH"[n.id];
        if(fault==Fault::Prepare && n.id==failGate)return {CcfBulkAssessment::Unknown,false,0,1,0};
        ++n.refs;return {CcfBulkAssessment::SourceReturned,true,0,1,1};
    }
    CcfBulkReleaseResult disableUnprepareActual(){
        auto &n=**fields.slot->node;assert(used && n.refs==2);
        trace+="amh"[n.id];
        if(fault==Fault::Release && n.id==failGate)return {};
        --n.refs;return {CcfBulkReleaseAssessment::SourceVoidReturned,1,1};
    }
};
enum class RateApplicationAssessment {Unknown, SourceReturned};
struct RateApplicationResult {
    RateApplicationAssessment assessment;
    bool source_return_available;
    int32_t source_return;
    struct {bool new_rates_ready;} preparation;
};
class NativeCcfSetRate {
    uint64_t &rate;
public:
    template<class Framework> NativeCcfSetRate(uint64_t *output,Framework &):rate(*output){}
    RateApplicationResult setRateActual(uint64_t requested){
        assert(requested==1599999999);
        trace+='R';
        if(fault==Fault::RateUnknown)return {};
        if(fault==Fault::RateRefused || fault==Fault::RatePartial)
            return {RateApplicationAssessment::SourceReturned,true,-16,{fault==Fault::RatePartial}};
        rate=fault==Fault::RateZero?0:1600000000;
        return {RateApplicationAssessment::SourceReturned,true,0,{true}};
    }
};
class NativeClockRoot {
public:
    struct Consumer {NativeCcfPrepareNode *lifecycle;uint64_t *rate;};
    struct Core {
        NativeClockHardware hardware{nullptr};
        NativeCcfPrepareNode lifecycle;
        unsigned node;
        struct State {
            bool enabled(unsigned id,bool &v){
                trace+="XYZ"[id];
                if(id==failGate && fault==Fault::UnknownRead)return false;
                v=id!=failGate || fault!=Fault::ReadOff;return true;
            }
        } state;
        bool rpm_enabled=false;
        Core *next=nullptr;
        uint64_t rate=588000000;
        unsigned prepare_count=1;bool orphan=false;
        Core *parent=nullptr;
        Consumer user{&lifecycle,&rate};
        explicit Core(unsigned id):lifecycle{id},node(id){}
    };
    Core axi{0},mvs{1},hardware{2},source{3},*cores_=&axi;
    IORecursiveLock prepare{};
    IOSimpleLock enable{};
    struct {struct {IORecursiveLock *prepare_gate;IOSimpleLock *enable_gate;} framework_;
            bool pending_=false,stopped_=false;} registry_{{&prepare,&enable}};
    bool stopped_=false;
    NativeClockFirmwareNamespace firmware_{&prepare};
    NativeClockObservedHardware observed{188,&axi.hardware};
    NativeClockHardware *table[7]{};
    NativeClockFirmwareNode board{},gcc{},video{};
    OSObject owner;
    explicit NativeClockRoot(){
        axi.next=&mvs;mvs.next=&hardware;hardware.next=&source;source.parent=&axi;
        board.lifetime=gcc.lifetime=video.lifetime=&owner;
        gcc.parent=video.parent=&board;gcc.clock_cells=video.clock_cells=1;
        gcc.full_name=gccRuntimePath;gcc.full_name_extent=sizeof(gccRuntimePath);video.full_name="/videocc";video.full_name_extent=sizeof("/videocc");
        table[3]=fault==Fault::WrongProvider && failGate==3 ? &hardware.hardware : &source.hardware;
        table[2]=fault==Fault::WrongProvider && failGate==2?&mvs.hardware:&hardware.hardware;
        table[6]=fault==Fault::WrongProvider && failGate<2?&axi.hardware:&mvs.hardware;
        IORecursiveLockLock(&prepare);
        assert(firmware_.publishObservedProvider(gcc,&observed,1,owner)==ClockNamespaceAssessment::RecordPublished);
        assert(firmware_.publishProvider(video,NativeClockProviderKind::Qcom,nullptr,0,owner,table,7)==ClockNamespaceAssessment::RecordPublished);
        IORecursiveLockUnlock(&prepare);
    }
    void *allocate(size_t n,size_t){return IOMallocZero(n);}
    bool actualCoreReady(NativeClockHardware &hw,const char *name,size_t size,NativeRateOps op){
        assert(prepare.held && size==strlen(name)+1);
        return (&hw==&source.hardware && !strcmp(name,"video_cc_mvs0_clk_src") && op==NativeRateOps::MiCodeVideoMvs0Rcg2) ||
               (&hw==&axi.hardware && !strcmp(name,"gcc_video_axi0_clk") && op==NativeRateOps::MiCodeGccVideoAxi0Branch2) ||
               (&hw==&hardware.hardware && !strcmp(name,"video_cc_mvs0_clk") && op==NativeRateOps::MiCodeVideoBranch2) ||
               (&hw==&mvs.hardware && !strcmp(name,"video_cc_mvs0c_clk") && op==NativeRateOps::MiCodeVideoBranch2);
    }
    bool createConsumer(NativeClockHardware *hw,const NativeClockFirmwareNode &applicant,Consumer *&out){
        assert(&applicant==&board && prepare.held);out=hw==&source.hardware?&source.user:hw==&axi.hardware?&axi.user:(hw==&mvs.hardware?&mvs.user:&hardware.user);return true;
    }
#include "../IrisControllerClockRootMethods26.inc"
};
#include "../IrisControllerClockRoot26.inc"
}
int main(){
    using namespace ZornGen7Clock;
    for(auto f:{Fault::None,Fault::WrongProvider,Fault::Prepare,Fault::UnknownRead,Fault::ReadOff,Fault::Release}){
        for(unsigned index=0;index<2;++index){
            fault=f;failGate=index;trace.clear();NativeClockRoot root;IORecursiveLock startup{};
            assert(!root.bindIrisControllerClocks26(root.gcc,root.video,&startup,root.owner));
            IORecursiveLockLock(&startup);
            root.gcc.full_name="/gcc";root.gcc.full_name_extent=sizeof("/gcc");
            assert(!root.bindIrisControllerClocks26(root.gcc,root.video,&startup,root.owner));
            root.gcc.full_name=gccRuntimePath;root.gcc.full_name_extent=sizeof(gccRuntimePath);
            bool bound=root.bindIrisControllerClocks26(root.gcc,root.video,&startup,root.owner);
            if(f==Fault::WrongProvider){assert(!bound && trace.empty());continue;}
            assert(bound);
            bool clean;int32_t raw;
            assert(root.enableIrisControllerClocks26(&startup,clean,raw)!=0 && trace.empty());
            IORecursiveLockUnlock(&startup);
            auto r=root.enableIrisControllerClocks26(&startup,clean,raw);
            if(f==Fault::ReadOff){
                assert(r && clean && raw==-22 && trace==(index?"AXMYma":"AXa"));
                assert(root.axi.lifecycle.refs==1 && root.mvs.lifecycle.refs==1);
            } else if(f==Fault::Prepare || f==Fault::UnknownRead){
                const auto prefix=trace;
                assert(r && !clean && raw==INT32_MIN);
                assert(!root.releaseIrisControllerClocks26(&startup) && prefix==trace);
                assert(root.enableIrisControllerClocks26(&startup,clean,raw)!=0 && prefix==trace);
            } else {
                assert(!r && !raw && !clean && trace=="AXMY");
                assert(root.enableIrisControllerClocks26(&startup,clean,raw)!=0);
                bool released=root.releaseIrisControllerClocks26(&startup);
                if(f==Fault::Release){assert(!released && trace==(index?"AXMYm":"AXMYma"));continue;}
                assert(released && trace=="AXMYma" && root.axi.lifecycle.refs==1 && root.mvs.lifecycle.refs==1);
                assert(!root.enableIrisControllerClocks26(&startup,clean,raw) && root.releaseIrisControllerClocks26(&startup));
                assert(trace=="AXMYmaAXMYma");
            }
        }
    }
    for(auto failure:{Fault::None,Fault::WrongProvider,Fault::ReadOff,Fault::UnknownRead,Fault::Prepare,Fault::Release}){
        fault=failure;failGate=2;trace.clear();
        NativeClockRoot root;IORecursiveLock startup{};IORecursiveLockLock(&startup);
        bool clean;int32_t raw;
        bool bound=root.bindIrisControllerClocks26(root.gcc,root.video,&startup,root.owner);
        IORecursiveLockUnlock(&startup);
        if(failure==Fault::WrongProvider){assert(!bound && trace.empty());continue;}
        assert(bound && root.enableIrisHardwareClock26(&startup,clean,raw)!=0 && trace.empty());
        assert(!root.enableIrisControllerClocks26(&startup,clean,raw));
        auto status=root.enableIrisHardwareClock26(&startup,clean,raw);
        if(failure==Fault::ReadOff){
            assert(status && clean && raw==-22 && trace=="AXMYHZh" && root.hardware.lifecycle.refs==1);
            assert(root.releaseIrisControllerClocks26(&startup));
        } else if(failure==Fault::Prepare || failure==Fault::UnknownRead){
            assert(status && !clean && !root.releaseIrisControllerClocks26(&startup));
            assert(!root.releaseIrisHardwareClock26(&startup) && root.mvs.lifecycle.refs==2);
        } else {
            assert(!status && !raw && trace=="AXMYHZ" && root.hardware.lifecycle.refs==2);
            assert(!root.releaseIrisControllerClocks26(&startup));
            bool dropped=root.releaseIrisHardwareClock26(&startup);
            if(failure==Fault::Release)assert(!dropped && !root.releaseIrisControllerClocks26(&startup));
            else {
                assert(dropped && root.releaseIrisControllerClocks26(&startup) && trace=="AXMYHZhma");
                assert(!root.enableIrisControllerClocks26(&startup,clean,raw));
                assert(!root.enableIrisHardwareClock26(&startup,clean,raw));
                assert(root.releaseIrisHardwareClock26(&startup) && root.hardware.lifecycle.refs==1);
                assert(root.releaseIrisControllerClocks26(&startup));
            }
        }
    }
    for(auto mode:{Fault::None,Fault::WrongProvider,Fault::RateRefused,Fault::RatePartial,Fault::RateUnknown,Fault::RateZero}){
        fault=mode;failGate=3;trace.clear();NativeClockRoot root;IORecursiveLock startup{};
        IORecursiveLockLock(&startup);
        const bool bound=root.bindIrisControllerClocks26(root.gcc,root.video,&startup,root.owner);
        IORecursiveLockUnlock(&startup);
        if(mode==Fault::WrongProvider){assert(!bound);continue;}
        bool clean;int32_t raw;uint64_t actual;
        assert(bound && root.setIrisStartupRate26(&startup,raw,actual)!=0 && trace.empty());
        assert(!root.enableIrisControllerClocks26(&startup,clean,raw));
        assert(!root.enableIrisHardwareClock26(&startup,clean,raw));
        auto result=root.setIrisStartupRate26(&startup,raw,actual);
        assert(trace=="AXMYHZR");
        if(mode==Fault::None || mode==Fault::RateRefused){
            assert(!result && actual==(mode==Fault::None?1600000000:588000000) && raw==(mode==Fault::None?0:-16));
            assert(root.releaseIrisHardwareClock26(&startup) && root.releaseIrisControllerClocks26(&startup));
        } else {
            assert(result && !actual && !root.releaseIrisHardwareClock26(&startup));
        }
    }
    puts("PASS source clock ID, x3 startup request, known refusal, missing rate and partial transition retention");
    puts("PASS VIDC hardware clock binding, per-stage faults, peer refs and repeated release");
    for(auto p:rawAllocations)std::free(p);
    puts("PASS native provider lookup and controller clock order, peer references, two cycles and per-gate failures; simulated CCF/MMIO");
}
