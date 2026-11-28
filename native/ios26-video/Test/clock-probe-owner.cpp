/* SPDX-License-Identifier: GPL-2.0-only */
// Production board sequence; real native CCF/supply/MMIO execution is covered
// separately, never replaced by these host-only ordering/failure boundaries.
#include "resource-fixture.h"
#include "ClockProbeActualResults.h"
#include "VidcResetReference.h"
#include "VidcRegisterReference.h"
#include <array>
#include "../../clock/LucidOleConfigure.h"
#include <cstdio>
#include <functional>
constexpr int kIOReturnUnsupported=9;
struct IORecursiveLock {bool held=false;};
void IORecursiveLockLock(IORecursiveLock *p){assert(p && !p->held);p->held=true;}
void IORecursiveLockUnlock(IORecursiveLock *p){assert(p && p->held);p->held=false;}
bool IORecursiveLockHaveLock(IORecursiveLock *p){return p && p->held;}
struct IOSimpleLock {};
static IOSimpleLock *activeLock;
static unsigned writes, delays;
static uintptr_t expectedBase;
static uint32_t expectedOffset, registerValue;
bool IOSimpleLockLockDisableInterrupt(IOSimpleLock *p){assert(p && !activeLock);activeLock=p;return true;}
void IOSimpleLockUnlockEnableInterrupt(IOSimpleLock *p,bool irq){assert(irq && activeLock==p);activeLock=nullptr;}
// The GDSC and both reset lines operate on distinct words in the same fixture.
static bool controllerTest, missingPowerAck;
static unsigned resetWrite, dropWrite;
static uint32_t gdsc, hardwareGdsc, axi, mvs;
static bool missingHardwareAck;
static std::string resetTrace;
using RegisterAccess=std::array<uint32_t,3>;
static std::vector<RegisterAccess> vidcAccess;
static bool pendingBarrier=false,inPrimary=false;
static uint32_t irqStatus=0, wrapperMask=0;

constexpr uint32_t initialWord=0x5aa55aff;
constexpr int kIOReturnBusy=10,kIOReturnTimeout=11;
uint32_t OSReadLittleInt32(volatile void *base,uint32_t offset){
    const uintptr_t address=reinterpret_cast<uintptr_t>(base);
    if (controllerTest) {
        if(address==0x300000) {
            assert(!(gdsc&1) && !(hardwareGdsc&1) && !pendingBarrier && offset<0xf0000 && !(offset&3));
            assert(!inPrimary);
            const auto word=offset==0xb000c?irqStatus:offset==0xb0010?wrapperMask:initialWord;
            pendingBarrier=true;vidcAccess.push_back({'R',offset,word});return word;
        }
        if (address==0x100000 && offset==0x80a4) { assert(!activeLock && !(gdsc&1)); return hardwareGdsc; }
        if (address==0x100000 && offset==0x80a8) {
            assert(!activeLock && !(gdsc&1));
            return missingHardwareAck ? 0 : 1u << ((hardwareGdsc&1) ? 15 : 16);
        }
        if (address==0x100000 && offset==0x804c) { assert(!activeLock); return gdsc; }
        if (address==0x100000 && offset==0x8050) {
            assert(!activeLock);
            return missingPowerAck ? 0 : 1u << ((gdsc&1) ? 15 : 16);
        }
        assert(activeLock && !(gdsc&1) && !missingPowerAck);
        if (address==0x200000 && offset==resetOffsets[0]) return axi;
        assert(address==0x100000 && offset==resetOffsets[2]);
        return mvs;
    }
    assert(activeLock && address==expectedBase && offset==expectedOffset);
    return registerValue;
}
void OSWriteLittleInt32(volatile void *base,uint32_t offset,uint32_t value){
    if(controllerTest && reinterpret_cast<uintptr_t>(base)==0x300000) {
        assert(!(gdsc&1) && !(hardwareGdsc&1) && !pendingBarrier && offset<0xf0000 && !(offset&3));
        assert(!inPrimary);
        if(offset==0xb0010)wrapperMask=value;
        pendingBarrier=true;vidcAccess.push_back({'W',offset,value});return;
    }
    const auto old=OSReadLittleInt32(base,offset);
    if (controllerTest) {
        if (offset==0x80a4) { hardwareGdsc=value; return; }
        if (offset==0x804c) { gdsc=value; return; }
        assert((old^value)==4);
        const bool bus=offset==resetOffsets[0];
        resetTrace+=bus ? ((value&4)?'A':'a') : ((value&4)?'C':'c');
        if (++resetWrite!=dropWrite) (bus?axi:mvs)=value;
        return;
    }
    assert((old^value)==4);
    registerValue=value;
    ++writes;
}
void OSSynchronizeIO(){assert(activeLock || controllerTest);pendingBarrier=false;}
void IODelay(unsigned us){
    if (controllerTest) { assert(!activeLock && (us==1 || us==1500)); return; }
    assert(!activeLock && us==1 && (registerValue&4));++delays;
}
void IOSleep(unsigned ms){
    assert(controllerTest && ms==1 && !activeLock && (axi&4) && (mvs&4));
    resetTrace+='W';
}
#include "../IrisVidcReset26.cpp"
#include "../IrisGdsc26.cpp"
enum Fault {Good,Interface,Configure0,Configure1,Keep,Core0,Core1,Ready0,Ready1,Unknown0,Unknown1};
Fault fault=Good;std::string events;IORecursiveLock *startup,*prepare;
int raw_config[2]{};
#define IRIS_PLL_CONFIGURATION26_H
class IrisPllConfiguration26 {
    unsigned index_;
public:
    IrisPllConfiguration26(IOMemoryMap &,IORecursiveLock &g,unsigned i):index_(i){assert(&g==prepare && g.held);}
    ZornLucidOle::ConfigureResult configure(){
        assert(startup->held && prepare->held);events+=index_?'1':'0';
        return {fault!=(index_?Configure1:Configure0),raw_config[index_]};
    }
    ZornLucidOle::ConfigureResult keepControllerClocksEnabled(){
        assert(!index_ && startup->held && prepare->held);events+='K';return {fault!=Keep,0};
    }
};
namespace ZornGen7Clock {
enum class NativeRateOps {MiCodeVideoPll0LucidOle,MiCodeVideoPll1LucidOle};
struct NativeClockHardware {unsigned index;};
struct NativeClockRoot {
    enum GateFault {NoFault, Bind, ReadbackOff, Unknown, Drop} gateFault=NoFault;
    bool live=false,hardwareLive=false;
    GateFault hardwareFault=NoFault;
    std::function<void()> duringClock;
    bool rateUnknown=false;
    IOReturn setIrisStartupRate26(IORecursiveLock *s,int32_t &raw,uint64_t &rate){
        assert(s==startup && !s->held && !prepare->held && hardwareLive);
        if(duringClock)duringClock();
        raw=rateUnknown?INT32_MIN:0;rate=rateUnknown?0:1600000000;
        return rateUnknown?kIOReturnNotReady:kIOReturnSuccess;
    }
    IOReturn enableIrisHardwareClock26(IORecursiveLock *s,bool &clean,int32_t &error){
        assert(s==startup && !s->held && !prepare->held && live && !hardwareLive && !(hardwareGdsc&1));
        clean=hardwareFault==ReadbackOff;error=clean?-22:hardwareFault==Unknown?INT32_MIN:0;
        hardwareLive=!clean;return clean || hardwareFault==Unknown?kIOReturnNotReady:kIOReturnSuccess;
    }
    bool releaseIrisHardwareClock26(IORecursiveLock *s){
        assert(s==startup && !s->held && !prepare->held && live && hardwareLive && !(hardwareGdsc&1));
        if(hardwareFault==Drop)return false;
        hardwareLive=false;return true;
    }
    bool bindIrisControllerClocks26(int gcc,int video,IORecursiveLock *s,OSObject &){
        assert(s==startup && s->held && !prepare->held && gcc==1 && video==2);
        return gateFault!=Bind;
    }
    IOReturn enableIrisControllerClocks26(IORecursiveLock *s,bool &clean,int32_t &error){
        assert(s==startup && !s->held && !prepare->held && !live && !(gdsc&1) && resetTrace=="ACWac");
        clean=gateFault==ReadbackOff;
        error=clean?-22:gateFault==Unknown?INT32_MIN:0;
        live=!clean;return clean || gateFault==Unknown?kIOReturnNotReady:kIOReturnSuccess;
    }
    bool releaseIrisControllerClocks26(IORecursiveLock *s){
        assert(s==startup && !s->held && !prepare->held && live && !(gdsc&1));
        if(gateFault==Drop)return false;
        live=false;return true;
    }
    ClockCoreFactoryResult registerActual(NativeClockHardware &hw,OSObject &){
        assert(startup->held && prepare->held);events+=hw.index?'b':'a';
        ClockCoreFactoryResult r{};r.source_return_available=fault!=(hw.index?Unknown1:Unknown0);
        r.source_return=fault==(hw.index?Core1:Core0)?-5:0;
        r.core_initialized=r.source_return_available && !r.source_return;return r;
    }
    bool actualCoreReady(NativeClockHardware &hw,const char *name,size_t bytes,NativeRateOps ops){
        assert(startup->held && prepare->held && bytes==sizeof("video_cc_pll0"));
        assert(std::string(name)==(hw.index?"video_cc_pll1":"video_cc_pll0"));
        assert(ops==(hw.index?NativeRateOps::MiCodeVideoPll1LucidOle:NativeRateOps::MiCodeVideoPll0LucidOle));
        events+=hw.index?'B':'A';return fault!=(hw.index?Ready1:Ready0);
    }
};
}
using kern_return_t=int;
struct HostSemaphore {unsigned posted=0;bool live=false;} hostSemaphore;
using semaphore_t=HostSemaphore *;
constexpr int SYNC_POLICY_FIFO=0,KERN_SUCCESS=0,KERN_FAILURE=5,KERN_NAME_EXISTS=13,
    KERN_OPERATION_TIMED_OUT=49,KERN_RESOURCE_SHORTAGE=3,KERN_INVALID_ARGUMENT=4,NSEC_PER_MSEC=1000000;
static std::function<void()> duringWait;
static bool enableFails=false,primaryMaskFails=false,threadMaskFails=false,immediate=false;
static bool enabled=false;
static void (*primary)(void *,uint32_t);
static void *registered;
static int attachResult=0;
int semaphore_create(int,semaphore_t *out,int policy,int count){
    assert(!hostSemaphore.live && policy==SYNC_POLICY_FIFO && !count);
    hostSemaphore={0,true};*out=&hostSemaphore;return 0;
}
int semaphore_destroy(int,semaphore_t event){
    assert(!registered && event==&hostSemaphore && event->live);event->live=false;return 0;
}
int semaphore_signal(semaphore_t event){
    assert(event->live && inPrimary);++event->posted;return 0;
}
void clock_interval_to_deadline(uint32_t ms,unsigned scale,uint64_t *d){
    assert(ms && scale==NSEC_PER_MSEC);*d=uint64_t(ms)*scale;
}
int semaphore_wait_deadline(semaphore_t event,uint64_t deadline){
    assert(event->live && deadline && !startup->held && !prepare->held);
    if(duringWait)duringWait();
    if(!event->posted)return KERN_OPERATION_TIMED_OUT;
    --event->posted;return 0;
}
static void interruptNow(){
    assert(registered && enabled && !inPrimary);inPrimary=true;primary(registered,206);inPrimary=false;
}
#include "../IrisClockProbeStorage26.inc"
struct IrisInterfaceStorage26 {enum Phase {Prepared,Enabled,Retained};Phase phase=Prepared;};
struct Clock {ZornGen7Clock::NativeClockHardware hardware_;};
struct IrisBranchClocksStorage26 { enum Phase {Empty,Published};Phase phase=Published; };
struct IrisSupplyStorage26 {
    enum State {Prepared,Enabled};
    struct {State state=Enabled;} rails[3];
    bool ready=true,retained=false,busy=false,controllerOwnsParent=false;
};
class ZornGen7IccInputs26 {
public:
    bool held=false, failRaise=false, failLower=false;
    unsigned calls=0;
};
IOReturn irisVideoBandwidth26(ZornGen7IccInputs26 &icc, bool enable)
{
    assert(startup->held && !prepare->held && icc.held!=enable);
    ++icc.calls;
    if (enable ? icc.failRaise : icc.failLower) return kIOReturnNotReady;
    icc.held=enable;
    return kIOReturnSuccess;
}
extern "C" int gic_v3_spi_attach_masked(uint32_t id,bool edge,void (*handler)(void*,uint32_t),void *context){
    assert(id==206 && !edge && !registered && !enabled && startup->held && !inPrimary);
    if(!attachResult || attachResult==KERN_FAILURE){
        registered=context;primary=handler;
    }
    return attachResult;
}
extern "C" int gic_v3_spi_set_enabled_checked(uint32_t id,void *context,bool on){
    assert(id==206 && context==registered && (inPrimary || startup->held));
    if(on?enableFails:inPrimary?primaryMaskFails:threadMaskFails)return KERN_FAILURE;
    enabled=on;
    if(on && immediate)interruptNow();
    return KERN_SUCCESS;
}
extern "C" void gic_v3_spi_detach(uint32_t id){
    assert(id==206 && registered && !enabled && !inPrimary);registered=nullptr;primary=nullptr;
}
struct Storage {
    int gcc=1;
    struct Graph {struct {struct {int *node;} gcc;} graph;} graph{{{&gcc}}}, *owned_native_clock_graph=&graph;
    ZornGen7IccInputs26 *gpu_icc_inputs=nullptr;
    bool gpu_icc_inputs_ready=true, gpu_icc_qos_ready=true;
    struct {IORecursiveLock *startup,*clock_prepare;IOSimpleLock *clock_enable;} gates;
    struct {volatile void *mapped=reinterpret_cast<volatile void *>(0x200000);size_t bytes=0x3201c;uint32_t source_word_origin=0;} owned_gcc;
    unsigned stage=0;ZornGen7Clock::NativeClockRoot *clocks;
    struct {bool cpu_graph_complete=true;} owned_native_graph;
    struct {bool ready=true,retained=false;Clock *pll[2];int node=2;} iris_pll_clocks;
    struct {bool borrowed=true,retained=false;IOMemoryMap *map,*vidcMap;IOService *providers[4];} iris_resources;
    IrisSupplyStorage26 iris_supplies;IrisBranchClocksStorage26 iris_branch_clocks;
    IrisInterfaceStorage26 iris_interface;IrisClockProbeStorage26 iris_clock_probe;
};
class ZornGen7DarwinBoardOwner:public OSObject {
public:
    struct Stage {static constexpr unsigned CpuReady=0;};Storage *storage_;
    explicit ZornGen7DarwinBoardOwner(Storage &s):storage_(&s){}
    alignas(IrisGdsc26) unsigned char domainMemory[2][sizeof(IrisGdsc26)];
    unsigned allocations=0;
    void *allocate(size_t bytes,size_t alignment){
        assert(bytes==sizeof(domainMemory[0]) && alignment==alignof(IrisGdsc26) && allocations<2);
        return domainMemory[allocations++];
    }
    OSObject peer;
    bool peerXo(bool acquire){
        IORecursiveLockLock(startup);IORecursiveLockLock(prepare);
        auto &r=storage_->iris_clock_probe.resets;
        const bool ok=acquire?r.acquireXo(peer):r.releaseXo(peer);
        IORecursiveLockUnlock(prepare);IORecursiveLockUnlock(startup);
        return ok;
    }
    IOReturn power(){IORecursiveLockLock(startup);auto r=powerIrisControllerBeforeClocks26();IORecursiveLockUnlock(startup);return r;}
    IOReturn unwind(){IORecursiveLockLock(startup);auto r=unwindIrisControllerBeforeClocks26();IORecursiveLockUnlock(startup);return r;}
    void checkResets(){
        using Line=IrisVidcReset26::Line;
        auto &r=storage_->iris_clock_probe.resets;
        assert(!r.set(Line::Axi,true));
        IORecursiveLockLock(startup);
        assert(!r.set(Line::Axi,true));
        IORecursiveLockLock(prepare);
        for(unsigned i=0;i<4;++i){
            const auto line=static_cast<Line>(i);
            expectedBase=i?0x100000:0x200000;
            expectedOffset=resetOffsets[i];
            registerValue=0x800000a1;writes=delays=0;
            if (line==Line::Xo) {
                assert(!r.set(line,true) && r.acquireXo(*this) && !r.acquireXo(peer));
                assert(!r.set(line,true,&peer) && !r.releaseXo(peer));
            }
            assert(r.set(line,true,this) && r.set(line,true,this) && writes==1);
            if(line==Line::Xo)assert(!r.releaseXo(*this));
            assert(r.set(line,false,this) && r.pulse(line,this));
            if(line==Line::Xo)assert(r.releaseXo(*this));
            assert(registerValue==0x800000a1 && writes==4 && delays==1);
        }
        assert(!r.pulse(static_cast<Line>(4)));
        IORecursiveLockUnlock(prepare);
        IORecursiveLockUnlock(startup);
    }
    bool callable()const{return !startup->held && !prepare->held;}
    IOReturn enableIrisInterface26(int32_t &raw){
        assert(!startup->held && !prepare->held);events+='E';raw=fault==Interface?-6:0;
        storage_->iris_interface.phase=fault==Interface?IrisInterfaceStorage26::Retained:IrisInterfaceStorage26::Enabled;
        return fault==Interface?kIOReturnNotReady:kIOReturnSuccess;
    }
#include "../IrisClockProbeMethods26.inc"
};
#include "../IrisClockProbeOwner26.inc"
struct Fixture {
    IORecursiveLock start,gate;IOSimpleLock spin;IOService device;IOMemoryMap map{nullptr},vidcMap{nullptr,0xaa00000,0xf0000};
    ZornGen7Clock::NativeClockRoot root;Clock pll0{{0}},pll1{{1}};
    ZornGen7IccInputs26 icc;
    Storage s{};ZornGen7DarwinBoardOwner owner{s};
    Fixture(){assert(!pendingBarrier);vidcAccess.clear();
        hostSemaphore={};enabled=immediate=enableFails=primaryMaskFails=threadMaskFails=false;
        primary=nullptr;registered=nullptr;attachResult=irqStatus=0;wrapperMask=initialWord;duringWait=nullptr;
        s.iris_resources.providers[3]=&device;startup=&start;prepare=&gate;fault=Good;events.clear();raw_config[0]=raw_config[1]=0;
        s.gpu_icc_inputs=&icc;s.gates={&start,&gate,&spin};s.clocks=&root;s.iris_pll_clocks.pll[0]=&pll0;s.iris_pll_clocks.pll[1]=&pll1;
        s.iris_resources.map=&map;s.iris_resources.vidcMap=&vidcMap;s.iris_resources.providers[0]=s.iris_resources.providers[2]=&device;
        constexpr char value[]="qcom,pineapple-videocc-v2\0syscon";
        device.properties["compatible"].bytes.assign(value,value+sizeof(value));
    }
    void precondition(){int32_t raw;assert(owner.initializeIrisClockParents26(raw)!=0);
        assert(raw==INT32_MIN && events.empty() && s.iris_clock_probe.phase==IrisClockProbeStorage26::Empty && !start.held && !gate.held);}
};
int main(){
    using P=IrisClockProbeStorage26;using I=IrisInterfaceStorage26;
    for(int a:{0,1})for(int b:{0,1}){Fixture f;raw_config[0]=a;raw_config[1]=b;int32_t raw;
        assert(!f.owner.initializeIrisClockParents26(raw) && !raw && events=="E01KaAbB");
        assert(f.s.iris_clock_probe.phase==P::ParentsRegistered && f.s.iris_interface.phase==I::Enabled);
        assert(f.s.iris_clock_probe.configuration[0].source_return==a && f.s.iris_clock_probe.configuration[1].source_return==b);
        assert(!f.start.held && !f.gate.held);f.owner.checkResets();auto saved=events;
        assert(f.owner.initializeIrisClockParents26(raw)!=0 && events==saved);}
    const char *expected[]={"","E","E0","E01","E01K","E01Ka","E01KaAb","E01KaA","E01KaAbB","E01Ka","E01KaAb"};
    for(auto failure:{Interface,Configure0,Configure1,Keep,Core0,Core1,Ready0,Ready1,Unknown0,Unknown1}){
        Fixture f;fault=failure;int32_t raw;assert(f.owner.initializeIrisClockParents26(raw)!=0);
        assert(events==expected[failure] && f.s.iris_clock_probe.phase==P::Retained && f.s.iris_interface.phase==I::Retained);
        assert(!f.start.held && !f.gate.held);
        if(failure==Interface)assert(raw==-6);
        if(failure==Core0 || failure==Core1)assert(raw==-5);
        if(failure==Configure0 || failure==Configure1 || failure==Keep || failure==Unknown0 || failure==Unknown1)assert(raw==INT32_MIN);
        auto saved=events;assert(f.owner.initializeIrisClockParents26(raw)!=0 && events==saved);}
    for(unsigned index=0;index<2;++index){Fixture f;raw_config[index]=-5;int32_t raw;
        assert(f.owner.initializeIrisClockParents26(raw)!=0 && raw==-5 && events==(index?"E01":"E0"));}
    for(auto bad:{MapZero,MapOverflow,MapAddress,MapLength,MapCache}){
        Fixture f;failure=bad;int32_t raw;
        assert(f.owner.initializeIrisClockParents26(raw)!=0 && raw==INT32_MIN && events=="E01K");
        assert(f.s.iris_clock_probe.phase==P::Retained);
        failure=None;
    }
    {Fixture f;f.s.iris_interface.phase=I::Enabled;f.precondition();}
    {Fixture f;f.s.iris_pll_clocks.ready=false;f.precondition();}
    {Fixture f;f.s.iris_resources.borrowed=false;f.precondition();}
    {Fixture f;f.s.iris_resources.retained=true;f.precondition();}
    {Fixture f;f.s.iris_supplies.retained=true;f.precondition();}
    {Fixture f;f.s.owned_native_graph.cpu_graph_complete=false;f.precondition();}
    {Fixture f;f.device.pm_vars=&f;f.precondition();}
    {Fixture f;f.device.properties["compatible"].bytes[0]='x';f.precondition();}
    {Fixture f;f.device.properties["compatible"].bytes.pop_back();f.precondition();}
    for(unsigned faultIndex=0;faultIndex<=6;++faultIndex) {
        Fixture f; int32_t raw;
        assert(!f.owner.initializeIrisClockParents26(raw));
        controllerTest=true;gdsc=1;axi=mvs=0xa1;resetWrite=0;dropWrite=faultIndex;
        missingPowerAck=faultIndex==5;resetTrace.clear();
        f.s.iris_supplies.rails[2].state=IrisSupplyStorage26::Prepared;
        assert(f.owner.power()==kIOReturnNotReady && f.owner.allocations==0);
        f.s.iris_supplies.rails[2].state=IrisSupplyStorage26::Enabled;
        assert(f.owner.peerXo(true) && f.owner.power()==kIOReturnBusy && f.owner.allocations==0);
        assert(!f.icc.held && f.icc.calls==0 && f.owner.peerXo(false));
        auto status=f.owner.power();
        if (faultIndex>=1 && faultIndex<=5) {
            const char *prefix[]={"","A","AC","ACWa","ACWac",""};
            assert(status==(missingPowerAck?kIOReturnTimeout:kIOReturnNotReady));
            assert(f.icc.held && f.s.iris_supplies.controllerOwnsParent && resetTrace==prefix[faultIndex]);
            assert(f.owner.power()!=0 && f.owner.unwind()!=0 && resetTrace==prefix[faultIndex]);
        } else {
            assert(!status && resetTrace=="ACWac" && axi==0xa1 && mvs==0xa1);
            assert(f.owner.power()!=0 && f.s.iris_supplies.controllerOwnsParent);
            assert(f.owner.peerXo(true) && f.owner.unwind()==kIOReturnBusy && !(gdsc&1));
            assert(f.owner.peerXo(false));
            missingPowerAck=faultIndex==6;
            if(missingPowerAck){
                assert(f.owner.unwind()==kIOReturnTimeout && f.s.iris_supplies.controllerOwnsParent);
                assert(f.owner.unwind()!=0 && f.owner.power()!=0);
            } else {
                assert(!f.owner.unwind() && !f.icc.held && !f.s.iris_supplies.controllerOwnsParent && (gdsc&1));
                assert(!f.owner.power() && !f.owner.unwind() && f.owner.allocations==1);
                assert(resetTrace=="ACWacACWac");
            }
        }
        assert(!f.start.held && !f.gate.held && !activeLock);
        controllerTest=missingPowerAck=false;
    }
    {Fixture f;int32_t raw;assert(!f.owner.initializeIrisClockParents26(raw));
        f.s.gpu_icc_qos_ready=false;
        assert(f.owner.power()==kIOReturnNotReady && !f.icc.held && !f.owner.allocations);
        f.s.gpu_icc_qos_ready=true;f.icc.failRaise=true;
        assert(f.owner.power()==kIOReturnNotReady && !f.owner.allocations &&
            f.s.iris_clock_probe.controllerPhase==P::ControllerPhase::Uncertain);}
    {Fixture f;int32_t raw;assert(!f.owner.initializeIrisClockParents26(raw));
        controllerTest=true;gdsc=1;axi=mvs=0xa1;resetWrite=dropWrite=0;
        assert(!f.owner.power() && f.icc.held);f.icc.failLower=true;
        assert(f.owner.unwind()==kIOReturnNotReady && f.icc.held && (gdsc&1));
        assert(f.owner.unwind()!=0 && f.owner.power()!=0);controllerTest=false;}
    using Root=ZornGen7Clock::NativeClockRoot;
    for(auto problem:{Root::NoFault,Root::Bind,Root::ReadbackOff,Root::Unknown,Root::Drop}){
        Fixture f;int32_t raw;assert(!f.owner.initializeIrisClockParents26(raw));f.root.gateFault=problem;
        controllerTest=true;gdsc=1;axi=mvs=0xa1;resetWrite=dropWrite=0;resetTrace.clear();
        auto r=f.owner.powerIrisController26(raw);
        if(problem==Root::Bind || problem==Root::ReadbackOff){
            assert(r && !f.icc.held && (gdsc&1) && !f.root.live);
            assert(problem==Root::Bind?resetTrace.empty():raw==-22);
        } else if(problem==Root::Unknown){
            assert(r && f.icc.held && !(gdsc&1) && f.owner.unwindIrisControllerBeforeHardware26()!=0);
        } else {
            assert(!r && !raw && f.icc.held && f.root.live && f.owner.powerIrisController26(raw)!=0);
            auto drop=f.owner.unwindIrisControllerBeforeHardware26();
            assert(problem==Root::Drop ? drop && f.icc.held && !(gdsc&1) : !drop && !f.icc.held && (gdsc&1));
        }
        assert(!f.start.held && !f.gate.held);controllerTest=false;
    }
    for(auto problem:{Root::NoFault,Root::ReadbackOff,Root::Unknown,Root::Drop}){
        Fixture f;int32_t raw;assert(!f.owner.initializeIrisClockParents26(raw));
        controllerTest=true;gdsc=hardwareGdsc=1;axi=mvs=0xa1;resetWrite=dropWrite=0;resetTrace.clear();
        f.s.iris_resources.providers[2]=nullptr;
        assert(f.owner.powerIrisHardware26(raw)!=0 && !f.owner.allocations);
        f.s.iris_resources.providers[2]=&f.device;
        assert(!f.owner.powerIrisController26(raw));f.root.hardwareFault=problem;
        assert(f.owner.peerXo(true) && f.owner.powerIrisHardware26(raw)==kIOReturnBusy && f.owner.peerXo(false));
        auto r=f.owner.powerIrisHardware26(raw);
        if(problem==Root::ReadbackOff){
            assert(r && raw==-22 && (hardwareGdsc&1) && f.root.live && f.icc.held);
            assert(!f.owner.unwindIrisControllerBeforeHardware26());
        } else if(problem==Root::Unknown){
            assert(r && !(hardwareGdsc&1) && f.owner.unwindIrisHardwareBeforeFirmware26()!=0);
            assert(f.owner.unwindIrisControllerBeforeHardware26()!=0 && f.icc.held);
        } else {
            assert(!r && f.root.hardwareLive && f.owner.unwindIrisControllerBeforeHardware26()!=0);
            if(problem==Root::Drop){
                assert(f.owner.unwindIrisHardwareBeforeFirmware26()!=0 && f.icc.held && !(hardwareGdsc&1));
            } else {
                assert(f.owner.peerXo(true) && f.owner.unwindIrisHardwareBeforeFirmware26()==kIOReturnBusy);
                assert(!f.root.hardwareLive && f.root.live && f.owner.peerXo(false));
                assert(!f.owner.unwindIrisHardwareBeforeFirmware26() && (hardwareGdsc&1));
                assert(!f.owner.powerIrisHardware26(raw) && !f.owner.unwindIrisHardwareBeforeFirmware26());
                assert(f.owner.allocations==2 && !f.owner.unwindIrisControllerBeforeHardware26());
            }
        }
        controllerTest=false;
    }
    for(auto problem:{Root::NoFault,Root::ReadbackOff,Root::Unknown}){
        Fixture f;int32_t raw;assert(!f.owner.initializeIrisClockParents26(raw));
        controllerTest=true;gdsc=hardwareGdsc=1;axi=mvs=0xa1;resetWrite=dropWrite=0;resetTrace.clear();
        f.root.hardwareFault=problem;
        auto status=f.owner.powerIrisHardware26(raw);
        if(problem==Root::NoFault){
            assert(!status && f.root.live && f.root.hardwareLive && f.icc.held);
            assert(!f.owner.unwindIrisHardwareBeforeFirmware26() && !f.owner.unwindIrisControllerBeforeHardware26());
        } else if(problem==Root::ReadbackOff){
            assert(status && raw==-22 && !f.icc.held && !f.root.live && (gdsc&1) && (hardwareGdsc&1));
        } else assert(status && f.icc.held && f.root.live && !(gdsc&1) && !(hardwareGdsc&1));
        controllerTest=false;
    }
    for(bool unknown:{false,true}){
        Fixture f;int32_t raw;assert(!f.owner.initializeIrisClockParents26(raw));
        controllerTest=true;gdsc=hardwareGdsc=1;axi=mvs=0xa1;resetWrite=dropWrite=0;resetTrace.clear();
        f.root.rateUnknown=unknown;unsigned calls=0;
        f.root.duringClock=[&] {
            ++calls;int32_t nested;
            assert(f.s.iris_clock_probe.controllerPhase==P::ControllerPhase::ClockTransition);
            assert(f.owner.powerIrisHardware26(nested)!=0 && f.owner.powerIrisController26(nested)!=0);
            assert(f.owner.unwindIrisControllerBeforeHardware26()!=0 && f.owner.unwindIrisHardwareBeforeFirmware26()!=0);
            assert(f.icc.held && f.root.hardwareLive && !f.start.held && !f.gate.held);
        };
        auto status=f.owner.powerIrisHardware26(raw);
        assert(calls==1 && !f.start.held && !f.gate.held);
        if(unknown)assert(status && raw==INT32_MIN && f.owner.unwindIrisHardwareBeforeFirmware26()!=0 && f.icc.held);
        else assert(!status && !raw && f.s.iris_clock_probe.startupCcfRate==1600000000 &&
            !f.owner.unwindIrisHardwareBeforeFirmware26() && !f.owner.unwindIrisControllerBeforeHardware26());
        controllerTest=false;
    }
    puts("PASS startup lock released during CCF/ARC, reentrant power and unwind refused, unknown rate retains domains");
    for(bool starting:{true,false}){
        Fixture f;int32_t raw;assert(!f.owner.initializeIrisClockParents26(raw));
        controllerTest=true;gdsc=hardwareGdsc=1;axi=mvs=0xa1;resetWrite=dropWrite=0;resetTrace.clear();
        assert(!f.owner.powerIrisController26(raw));
        if(!starting)assert(!f.owner.powerIrisHardware26(raw));
        missingHardwareAck=true;
        auto status=starting?f.owner.powerIrisHardware26(raw):f.owner.unwindIrisHardwareBeforeFirmware26();
        assert(status==kIOReturnTimeout && !f.root.hardwareLive && f.root.live && f.icc.held);
        assert(f.owner.unwindIrisControllerBeforeHardware26()!=0 && f.owner.unwindIrisHardwareBeforeFirmware26()!=0);
        controllerTest=missingHardwareAck=false;
    }
    {
        Fixture f;int32_t raw;assert(!f.owner.initializeIrisClockParents26(raw));
        controllerTest=true;gdsc=hardwareGdsc=1;axi=mvs=0xa1;resetWrite=dropWrite=0;resetTrace.clear();
        unsigned rateCalls=0;
        f.root.duringClock=[&]{++rateCalls;assert(f.owner.peerXo(true));};
        assert(f.owner.powerIrisHardware26(raw)==kIOReturnBusy && vidcAccess.empty() && f.icc.held);
        assert(f.owner.powerIrisHardware26(raw)==kIOReturnBusy && vidcAccess.empty());
        assert(f.owner.peerXo(false));
        f.s.iris_resources.vidcMap=&f.map;
        assert(f.owner.powerIrisHardware26(raw)==kIOReturnNotReady && vidcAccess.empty());
        f.s.iris_resources.vidcMap=&f.vidcMap;
        assert(!f.owner.powerIrisHardware26(raw) && rateCalls==1 && !pendingBarrier);
        std::vector<RegisterAccess> expected;
        for(const auto &r:expectedPresets) {
            expected.push_back({'R',r[0],initialWord});
            expected.push_back({'W',r[0],(initialWord&~r[2])|(r[1]&r[2])});
        }
        for(const auto &r:expectedDirect)expected.push_back({'W',r[0],r[1]});
        expected.push_back({'R',WRAPPER_INTR_MASK_IRIS33,initialWord});
        expected.push_back({'W',WRAPPER_INTR_MASK_IRIS33,initialWord &
            ~(WRAPPER_INTR_MASK_A2HWD_BMSK_IRIS33 | WRAPPER_INTR_MASK_A2HCPU_BMSK_IRIS33)});
        assert(vidcAccess==expected && f.owner.powerIrisHardware26(raw)!=0 && vidcAccess==expected);
        assert(!f.owner.unwindIrisHardwareBeforeFirmware26() && !f.owner.unwindIrisControllerBeforeHardware26());
        controllerTest=false;
    }
    for(int problem=0;problem<=9;++problem){
        Fixture f;int32_t raw;uint32_t status=~0u;
        assert(f.owner.waitIrisResponseIrq26(1,status)==kIOReturnNotReady && !status);
        assert(!f.owner.initializeIrisClockParents26(raw));
        controllerTest=true;gdsc=hardwareGdsc=1;axi=mvs=0xa1;resetWrite=dropWrite=0;resetTrace.clear();
        if(problem==1)attachResult=KERN_NAME_EXISTS;
        if(problem==2)attachResult=KERN_FAILURE;
        auto power=f.owner.powerIrisHardware26(raw);
        if(problem==1){
            assert(power==kIOReturnExclusiveAccess && !registered && !hostSemaphore.live);
            assert(!f.owner.unwindIrisHardwareBeforeFirmware26());
        }else if(problem==2){
            assert(power && registered && hostSemaphore.live && f.owner.unwindIrisHardwareBeforeFirmware26());
        }else{
            assert(!power && registered && !enabled && hostSemaphore.live && wrapperMask==(initialWord&~12u));
            irqStatus=problem==3?12:problem==7?0:0x40000004u;
            enableFails=problem==4;primaryMaskFails=problem==5;threadMaskFails=problem==8;
            immediate=problem==0;
            duringWait=[&]{
                uint32_t nested;assert(f.owner.waitIrisResponseIrq26(5,nested)==kIOReturnNotReady);
                assert(f.owner.unwindIrisHardwareBeforeFirmware26() && f.owner.retireIrisResponseIrq26());
                if(!immediate && problem!=6)interruptNow();
                if(problem==9)f.s.stage=1;
            };
            vidcAccess.clear();
            const auto result=f.owner.waitIrisResponseIrq26(50,status);
            if(problem==0 || problem==7 || problem==3){
                const std::vector<RegisterAccess> ack={{'R',WRAPPER_INTR_STATUS_IRIS33,irqStatus},{'W',CPU_CS_A2HSOFTINTCLR_IRIS33,1}};
                assert(status==irqStatus && vidcAccess==ack && !enabled);
                if(problem==3){
                    assert(result==kIOReturnError && f.owner.retireIrisResponseIrq26());
                }else{
                    assert(!result && !f.owner.waitIrisResponseIrq26(50,status));
                    wrapperMask=0x1200;
                    assert(!f.owner.retireIrisResponseIrq26() && !registered && !hostSemaphore.live);
                    assert(wrapperMask==(0x1200|(initialWord&12u)));
                }
            }else{
                assert(result==(problem==6?kIOReturnTimeout:kIOReturnNotReady) && !status && vidcAccess.empty());
                assert(f.owner.retireIrisResponseIrq26() && registered && hostSemaphore.live);
            }
            assert(f.owner.unwindIrisHardwareBeforeFirmware26() && f.root.hardwareLive && f.icc.held);
        }
        controllerTest=false;
    }
    puts("PASS Iris33 SPI 174 masked registration, preposted and delayed IRQ, thread-only ACK, repeat delivery, timeout, watchdog, mask failures and retirement");
    puts("PASS source-derived Iris33 register order, masks, 3 direct NoC writes, barriers, busy XO resume and wrong aperture refusal");
    puts("PASS Iris33 MVS0 hardware domain and gate, XO contention, power acknowledgement timeout and pre-firmware unwind");
    puts("PASS Iris33 clock and domain ownership: pre-hardware unwind, readback and unresolved CCF failure");
    puts("PASS Iris33 controller: powered GDSC, shared reset assertion/hold/release, pre-clock unwind, timeout and individual write faults");
    puts("PASS production board PLL sequence: actual ordering, positive1 retained, interface/config/core faults, no replay/implicit release; synthetic hardware/CCF boundaries");
}
