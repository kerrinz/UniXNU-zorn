#include "ZornLogContextRecord26.h"
// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <IOKit/IOLib.h>
#include "HoujiPanic26.h"
namespace ZornUfsCore26 {
struct PlatformRecordObservation {
    bool attempted = false;
    unsigned GPTReadsReturned = 0;
    IOReturn GPTReadRaw = kIOReturnNotReady;
    bool GPTPairMatched = false, writerLockObtained = false;
    bool writeReturned = false, readbackReturned = false, readbackMatched = false;
    IOReturn writeRaw = kIOReturnNotReady, readbackRaw = kIOReturnNotReady;
};
// Only a normal-thread, exclusively owned/prepared K80 transport. Native
// fresh GPT reads must match the archived exact pair before a single FUA
// write to the original unixnu-relative2291712 page. Original Hp26Record
// bytes are copied verbatim; no old GUI/wire ABI changes or extra fields.
// No misc/root/Data writer, caller-supplied LBA, retry or cache-sync opcode.
IOReturn persistPlatformRecordOnce(const Hp26Record &, PlatformRecordObservation &);
IOReturn persistPlatformRecordWithContextOnce(const Hp26Record &, const ZornLogContextRecord26 &, PlatformRecordObservation &);
}
