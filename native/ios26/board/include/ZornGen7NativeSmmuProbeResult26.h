// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
// Only successful actual ID reads publish each prefix word. Derived values
// are valid only when capabilitiesReady;no bank lease or translation here.
struct ZornGen7NativeSmmuProbeResult26 {
    bool ioBound=false,capabilitiesReady=false;
    uint32_t identificationReads=0,id0=0,id1=0,id2=0;
    uint32_t banks=0,s2banks=0,inputBits=0,outputBits=0,physicalBits=0,registerShift=0;
};
