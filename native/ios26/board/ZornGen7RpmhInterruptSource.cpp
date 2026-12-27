/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7RpmhInterruptSource.h"
#include "ZornGen7RpmhCompletion.h"
#include <IOKit/IOService.h>
namespace ZornGen7Rpmh {
OSDefineMetaClassAndStructors(ObservedInterruptSource,IOInterruptEventSource)
ObservedInterruptSource *ObservedInterruptSource::createRetained(OSObject *owner,Action action,
    IOService *provider,int index,CompletionRegistry &registry)
{
    auto *source=new ObservedInterruptSource;if(!source)return nullptr;
    source->registry_=&registry;
    source->initialized_=source->IOInterruptEventSource::init(owner,action,provider,index);
    source->initialization_returned_=true;
    // Do not release a possibly partially registered interrupt source here.
    return source;
}
void ObservedInterruptSource::fault(InterruptOperation operation,IOReturn raw)
{
    uint32_t expected=0;
    if(__atomic_compare_exchange_n(&fault_state_,&expected,1,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {
        fault_operation_=operation;fault_return_=raw;
        __atomic_store_n(&fault_state_,2,__ATOMIC_RELEASE);
    }
    // Only CPU refusal/latching: no disable/reset/free from this fault path.
    registry_->noteNativeInterruptFailure(operation,raw);
}
void ObservedInterruptSource::disable()
{
    if(!provider || intIndex<0)return;
    const IOReturn raw=provider->disableInterrupt(intIndex);
    if(!first_disable_returned_){first_disable_=raw;first_disable_returned_=true;}
    explicitDisable=true;enabled=false;
    if(raw!=kIOReturnSuccess)fault(InterruptOperation::Disable,raw);
}
void ObservedInterruptSource::enable()
{
    if(!provider || intIndex<0 || __atomic_load_n(&fault_state_,__ATOMIC_ACQUIRE))return;
    const IOReturn raw=provider->enableInterrupt(intIndex);
    if(!first_enable_returned_){first_enable_=raw;first_enable_returned_=true;}
    // XNU's original checkForWork performs level-trigger rearm via this virtual
    // method. A failed real rearm cannot leave its software enabled flag true.
    const bool admitted=raw==kIOReturnSuccess && !__atomic_load_n(&fault_state_,__ATOMIC_ACQUIRE);
    explicitDisable=!admitted;enabled=admitted;
    if(raw!=kIOReturnSuccess)fault(InterruptOperation::Enable,raw);
}
void ObservedInterruptSource::disableInterruptOccurred(void *refcon,IOService *provider,int index)
{
    if(!provider)return; // No fabricated IRQ/provider input.
    const IOReturn raw=provider->disableInterrupt(index);
    if(raw!=kIOReturnSuccess) {
        explicitDisable=true;enabled=false;
        fault(InterruptOperation::PrimaryDisable,raw);
    }
    // Same original statistics/producer count/workloop signal, without calling
    // the original primary handler (which would disable the provider twice).
    IOInterruptEventSource::normalInterruptOccurred(refcon,provider,index);
}
InterruptResult ObservedInterruptSource::actualResult() const
{
    InterruptResult out;
    out.initialization_returned=initialization_returned_;out.initialized=initialized_;
    out.initial_disable_returned=first_disable_returned_;out.initial_disable=first_disable_;
    out.initial_enable_returned=first_enable_returned_;out.initial_enable=first_enable_;
    if(__atomic_load_n(&fault_state_,__ATOMIC_ACQUIRE)==2) {
        out.fault_available=true;out.fault_operation=fault_operation_;out.fault_return=fault_return_;
    }
    return out;
}
}
