// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <IOKit/IOReturn.h>
#include <stdint.h>
// Completed CPU observation only. No resource pointer,firmware stability grant,
// clock readiness,ACK or GPU-start qualification is represented by this type.
struct ZornGen7CommandDbStatus26 {
    bool intentReturned=false;IOReturn intentRaw=kIOReturnNotReady;
    bool registryReturned=false,constructionReturned=false,captureReturned=false;
    IOReturn constructionRaw=kIOReturnNotReady,captureRaw=kIOReturnNotReady;
    bool readIntentReturned=false;IOReturn readIntentRaw=kIOReturnNotReady;
    bool mappingReturned=false,mappingAccepted=false,copyReturned=false;
    bool decoderReturned=false,headerObserved=false;uint32_t decoderRaw=0,observedVersion=0;
    uint64_t copiedBytes=0,entryCount=0;
};

struct ZornGen7CommandDbCapturedStatus26 {
    ZornGen7CommandDbStatus26 source;
    bool readerReturned=false;IOReturn readerRaw=kIOReturnNotReady;
    bool bindingReturned=false;IOReturn bindingRaw=kIOReturnNotReady;
    bool privateCaptureOrigin=false,dataReady=false,standaloneDeclared=false;
};
