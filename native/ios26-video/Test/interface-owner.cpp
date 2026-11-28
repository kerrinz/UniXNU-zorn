/* SPDX-License-Identifier: GPL-2.0-only */
// Production orchestration with failure-injectable clock/supply boundaries.
// These fixtures do not implement CCF, RPMh or hardware and are never linked
// into a candidate kernel. The native build checks the real backend ABI.
#include "resource-fixture.h"
#include <cstdio>
constexpr int kIOReturnUnsupported=9;
struct IORecursiveLock {bool held=false;};
void IORecursiveLockLock(IORecursiveLock *p){assert(!p->held);p->held=true;}
void IORecursiveLockUnlock(IORecursiveLock *p){assert(p->held);p->held=false;}
enum Fault {Good,Acquire,Readback,Floor0,Floor1,Lower0,Lower1};
Fault injected=Good;std::string events;IORecursiveLock *startup=nullptr;
struct IOSimpleLock {bool held=false;};
using IOInterruptState=unsigned;
uint32_t ahbWord;IOSimpleLock irqLock;
IOInterruptState IOSimpleLockLockDisableInterrupt(IOSimpleLock *lock){
    assert(startup->held && lock==&irqLock && !lock->held);lock->held=true;return 7;
}
void IOSimpleLockUnlockEnableInterrupt(IOSimpleLock *lock,IOInterruptState old){
    assert(lock==&irqLock && lock->held && old==7);lock->held=false;
}
void OSSynchronizeIO(){assert(irqLock.held);}
uint32_t OSReadLittleInt32(volatile void *base,size_t offset){
    assert(base==&ahbWord && offset==0x32004 && irqLock.held);events+='r';return ahbWord;
}
void OSWriteLittleInt32(volatile void *base,size_t offset,uint32_t value){
    assert(base==&ahbWord && offset==0x32004 && irqLock.held && value==(ahbWord|1u));
    events+='w';if(injected!=Readback)ahbWord=value;
}
namespace ZornGen7Clock {
struct NativeClockFirmwareConsumer {};
struct NativeClockRoot {
    bool irisInterfaceIsAlwaysOn26(const NativeClockFirmwareConsumer &,const int &,IORecursiveLock *gate){
        assert(gate==startup && gate->held);events+='A';return injected!=Acquire;
    }
};
}
using namespace ZornGen7Clock;
struct IrisSupplyStorage26 {
    enum State {Prepared,Enabled,Disabled};
    struct {State state=Prepared;} rails[3];
    bool ready=true,retained=false,busy=false;
};
struct IrisInterfaceStorage26 {
    enum Phase {Empty,Prepared,Transition,Enabled,Released,Retained};
    bool provider_bound=true,attempted=false;Phase phase=Empty;
};
struct Storage {
    struct {IORecursiveLock *startup;IOSimpleLock *clock_enable;} gates;
    struct {volatile void *mapped=&ahbWord;size_t bytes=0x32020;uint32_t source_word_origin=0;} owned_gcc;
    int node=0;
    struct Graph {struct {struct {int *node;} gcc;} graph;} graph{{{&node}}};
    Graph *owned_native_clock_graph=&graph;
    unsigned stage=0;NativeClockRoot *clocks;
    struct {bool cpu_graph_complete=true;} owned_native_graph;
    IrisInterfaceStorage26 iris_interface;
    struct {bool ready=true,retained=false;NativeClockFirmwareConsumer consumer;} iris_pll_clocks;
    IrisSupplyStorage26 iris_supplies;
    struct {IOService *providers[3];} iris_resources;
};
class ZornGen7DarwinBoardOwner:public OSObject {
public:
    struct Stage {static constexpr unsigned CpuReady=0;};
    Storage *storage_;
    explicit ZornGen7DarwinBoardOwner(Storage &s):storage_(&s){}
    bool callable()const{return !storage_->gates.startup->held;}
    IOReturn enableIrisSupply26(unsigned index,int32_t &error){
        assert(!startup->held);events+=index?'1':'0';error=INT32_MIN;
        if(injected==(index?Floor1:Floor0)){error=-5;return kIOReturnNotReady;}
        storage_->iris_supplies.rails[index].state=IrisSupplyStorage26::Enabled;return 0;
    }
    IOReturn disableIrisSupplyAfterQuiescence26(unsigned index,int32_t &error){
        assert(!startup->held);events+=index?'y':'x';error=INT32_MIN;
        if(injected==(index?Lower1:Lower0)){error=-5;return kIOReturnNotReady;}
        storage_->iris_supplies.rails[index].state=IrisSupplyStorage26::Disabled;return 0;
    }
#include "../IrisInterfaceMethods26.inc"
};
#include "../IrisInterfaceOwner26.inc"
struct Fixture {
    IORecursiveLock gate;IOService device;NativeClockRoot root;Storage storage{};ZornGen7DarwinBoardOwner owner{storage};
    Fixture(){startup=&gate;events.clear();injected=Good;ahbWord=0xa0;
        storage.gates={&gate,&irqLock};storage.clocks=&root;storage.iris_resources.providers[0]=&device;}
    void prepared(){assert(owner.prepareIrisInterface26()==0 && events=="Arwr" && ahbWord==0xa1);events.clear();}
};
int main(){
    using I=IrisInterfaceStorage26;
    {Fixture f;f.prepared();int32_t raw;assert(!f.owner.enableIrisInterface26(raw) && events=="01");
     assert(!f.owner.disableIrisInterfaceAfterQuiescence26(raw) && events=="01xy" && ahbWord==0xa1);
     assert(f.owner.disableIrisInterfaceAfterQuiescence26(raw)!=0 && events=="01xy");}
    {Fixture f;ahbWord=0xa1;assert(!f.owner.prepareIrisInterface26() && events=="Arr");}
    for(auto fault:{Acquire,Readback}){Fixture f;injected=fault;
        assert(f.owner.prepareIrisInterface26()!=0 && f.storage.iris_interface.phase==I::Retained && !irqLock.held);
        assert(events==(fault==Acquire?"A":"Arwr"));}
    for(auto fault:{Floor0,Floor1}){Fixture f;f.prepared();injected=fault;int32_t raw;
        assert(f.owner.enableIrisInterface26(raw)!=0 && raw==-5 && f.storage.iris_interface.phase==I::Retained);
        assert(events==(fault==Floor0?"0":"01"));}
    for(auto fault:{Lower0,Lower1}){Fixture f;f.prepared();int32_t raw;assert(!f.owner.enableIrisInterface26(raw));
        injected=fault;assert(f.owner.disableIrisInterfaceAfterQuiescence26(raw)!=0 && raw==-5 && f.storage.iris_interface.phase==I::Retained);
        assert(events==(fault==Lower0?"01x":"01xy"));}
    {Fixture f;f.storage.owned_gcc.bytes=0x32007;assert(f.owner.prepareIrisInterface26()!=0 && events=="A");}
    {Fixture f;f.device.properties["interconnects"].bytes={1};assert(f.owner.prepareIrisInterface26()==kIOReturnUnsupported && events.empty());}
    {Fixture f;f.device.pm_vars=&f;assert(f.owner.prepareIrisInterface26()==kIOReturnUnsupported && events.empty());}
    {Fixture f;f.storage.iris_interface.provider_bound=false;assert(f.owner.prepareIrisInterface26()==kIOReturnNotReady && events.empty());}
    {Fixture f;f.storage.iris_pll_clocks.retained=true;assert(f.owner.prepareIrisInterface26()==kIOReturnNotReady && events.empty());}
    {Fixture f;int32_t raw;
     f.prepared();assert(!f.owner.enableIrisInterface26(raw));
     f.storage.iris_supplies.rails[2].state=IrisSupplyStorage26::Enabled;
     assert(f.owner.disableIrisInterfaceAfterQuiescence26(raw)==kIOReturnNotReady);
     assert(events=="01" && f.storage.iris_interface.phase==I::Enabled);
     f.storage.iris_supplies.rails[2].state=IrisSupplyStorage26::Disabled;
     assert(!f.owner.disableIrisInterfaceAfterQuiescence26(raw) && events=="01xy");}
    puts("PASS GCC AHB keep-on and readback; runtime rail operations never gate the AHB or AXI0; synthetic IOKit/MMIO");
}
