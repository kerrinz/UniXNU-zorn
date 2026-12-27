// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornGen7TaskAdmission26.h"
#include <kern/task.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
#include <sys/kauth.h>
#include <security/mac_framework.h>
extern const struct io_filter_callbacks *gIOUCFilterCallbacks;
namespace {
bool openingContext(task_t task){return task && task==current_task() && preemption_enabled() &&
    !ml_at_interrupt_context() && ml_get_interrupts_enabled();}
}
IOReturn ZornGen7AdmitTaskService26(IOService &service,task_t task,UInt32 type)
{
    if(!openingContext(task))return kIOReturnBadArgument;
    // Same actual service MACF check as is_io_service_open_extended.
    return mac_iokit_check_open_service(kauth_cred_get(),&service,type)?
        kIOReturnNotPermitted:kIOReturnSuccess;
}
IOReturn ZornGen7AdmitTaskClient26(IOUserClient &client,task_t task,UInt32 type)
{
    if(!openingContext(task))return kIOReturnBadArgument;
    if(mac_iokit_check_open(kauth_cred_get(),&client,type))return kIOReturnNotPermitted;
    const auto *callbacks=gIOUCFilterCallbacks;
    if(!callbacks || !callbacks->io_filter_resolver || client.filterForTask(task,0))
        return kIOReturnSuccess;
    io_filter_policy_t policy=0;
    const auto raw=callbacks->io_filter_resolver(task,&client,type,&policy);
    // This exact XNU treats Unsupported as no filter,not a denial or a
    // sandbox waiver. Other failures remain their actual returned errors.
    if(raw==kIOReturnUnsupported)return kIOReturnSuccess;
    if(raw)return raw;
    // Transfer actual policy to the genuine IOUserClient's filter ledger.
    // Its ordinary external-method checks and base free own this policy;
    // do not free a temporary copy or set a sandbox-grant property.
    client.filterForTask(task,policy);return kIOReturnSuccess;
}
