/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>
// Mandatory actual exclusive cold QoS programming epoch. The owner must
// exclude unrelated fabric/QoS clients and hold actual power/security/access
// prerequisites through proxy votes,clock use,all RMW and normal recommit.
// Neither canonical CPU nodes nor source DT establish this condition. Retain
// real immutable callback context/code. No successful implementation supplied.
struct ZornGen7IccQosAuthority26 {
    void *cookie=nullptr;
    int (*acquireExclusiveProgrammingWindow)(void *,IOService &actualGemProvider,
        IOMemoryDescriptor &actualGemResource)=nullptr;
};
