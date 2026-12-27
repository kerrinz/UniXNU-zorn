/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <IOKit/IOInterruptEventSource.h>
namespace ZornGen7Rpmh {
class CompletionRegistry;
enum class InterruptOperation : uint32_t { None, Disable, Enable, PrimaryDisable };
struct InterruptResult {
    bool initialization_returned=false,initialized=false;
    bool initial_disable_returned=false,initial_enable_returned=false;
    IOReturn initial_disable=0,initial_enable=0; // Only valid with returned bit.
    bool fault_available=false;
    InterruptOperation fault_operation=InterruptOperation::None;
    IOReturn fault_return=0;
};
// Genuine IOInterruptEventSource subclass. One actual provider call per source
// operation, including level-trigger primary disable and ordinary rearm. No
// duplicate superclass disable/enable call, synthetic interrupt or IRQ route.
// Failed/partially initialized instances stay retained by the registry.
class ObservedInterruptSource final : public IOInterruptEventSource {
    OSDeclareDefaultStructors(ObservedInterruptSource)
public:
    static ObservedInterruptSource *createRetained(OSObject *,Action,IOService *,int,CompletionRegistry &);
    void enable() override;
    void disable() override;
    void disableInterruptOccurred(void *,IOService *,int) override;
    InterruptResult actualResult() const;
private:
    CompletionRegistry *registry_=nullptr;
    bool initialization_returned_=false,initialized_=false;
    bool first_disable_returned_=false,first_enable_returned_=false;
    IOReturn first_disable_=0,first_enable_=0;
    volatile uint32_t fault_state_=0; // 0 absent,1 publisher,2 complete.
    InterruptOperation fault_operation_=InterruptOperation::None;
    IOReturn fault_return_=0;
    void fault(InterruptOperation,IOReturn);
};
}
