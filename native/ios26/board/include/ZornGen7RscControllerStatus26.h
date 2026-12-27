// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <IOKit/IOReturn.h>
#include <stdint.h>
#include <mach/kern_return.h>
#include "ZornGicSpiObservation26.h"
// Actual returned CPU observations only. Neither an idle-looking status nor
// provider open is a cold/power/security/IRQ grant or a TCS completion event.
struct ZornGen7RscControllerStatus26 {
    bool operationReturned=false;IOReturn operationRaw=kIOReturnNotReady;
    bool providerReturned=false;IOReturn providerRaw=kIOReturnNotReady;
    bool providerOpened=false,descriptorObserved=false,mappingReturned=false,mappingAccepted=false;
    bool revisionRead=false,configurationRead=false,solverRead=false,irqEnableRead=false,irqStatusRead=false;
    uint32_t drvId=0,tcsOffset=0,revision=0,configuration=0,solver=0,irqEnable=0,irqStatus=0;
    uint32_t maximumTcs=0,commandsPerTcs=0,channelCount=0,tcsCount=0,activeMask=0;
    uint32_t statusReadMask=0,controlReadMask=0,commandEnableReadMask=0,busyObservedMask=0;
    uint32_t tcsStatus[32]{},tcsControl[32]{},tcsCommandEnable[32]{};
};

// Completed CPU snapshot of this boot's real managed preparation. No address,
// grant,controller accessor or hardware-success value is supplied by readers.
struct ZornGen7RscInstallStatus26 {
    bool constructed=false,installationReturned=false,installedDisabled=false,enableReturned=false;
    uint32_t installationAssessment=0;
    bool forwardAllowed=false;
};
struct ZornGen7RscManagedStatus26 {
    bool operationReturned=false;IOReturn operationRaw=kIOReturnNotReady;
    bool cpuPowerReturned=false;IOReturn cpuPowerRaw=kIOReturnNotReady;
    bool probeReturned=false;IOReturn probeRaw=kIOReturnNotReady;
    bool mapped=false,freshIdle=false,irqMaskReadBack=false,runtimeInputs=false;
    bool runtimeReturned=false;IOReturn runtimeRaw=kIOReturnNotReady;
    uint32_t channelsInitialized=0;
    ZornGen7RscInstallStatus26 install{};
    bool maskedAttachReturned=false;kern_return_t maskedAttachRaw=KERN_FAILURE;
    ZornGicSpiObservation26 gic{};
    bool arcReturned=false;IOReturn arcRaw=kIOReturnNotReady;
    bool clockNodesReturned=false;IOReturn clockNodesRaw=kIOReturnNotReady;
    bool gccRailsReturned=false;IOReturn gccRailsRaw=kIOReturnNotReady;
    bool gccReturned=false,gccComplete=false,gpuccReturned=false,gpuccComplete=false;
    bool graphReturned=false,graphComplete=false,listReturned=false,listComplete=false;
};
