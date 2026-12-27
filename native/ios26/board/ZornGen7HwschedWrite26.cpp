/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7HwschedQueue26.h"
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
namespace ZornGen7Hwsched26 {
CommandWriteAssessment Queues::writeCommandRaw(const uint32_t *command,size_t bytes)
{
    const uintptr_t src=reinterpret_cast<uintptr_t>(command);
    // Existing HFI header carries an8bit dword count. No fragment/carrier added.
    if (!src || (src&3u) || bytes<4 || bytes>255u*4u || (bytes&3u) ||
        src>UINTPTR_MAX-(bytes-1)) return CommandWriteAssessment::InputUnavailable;
    if (reset_.assessment!=QueueAssessment::SourceIndicesReset || !preflight(true))
        return CommandWriteAssessment::QueueUnavailable;
    const uintptr_t shared=reinterpret_cast<uintptr_t>(cpu_);
    if (src>=shared ? src-shared<actual_bytes_ : shared-src<bytes)
        return CommandWriteAssessment::InputUnavailable;
    if (((OSReadLittleInt32(command,0)>>8)&0xffu)!=bytes/4u)
        return CommandWriteAssessment::InputUnavailable;
    auto *memory=inputs_.actual_hfi_memory;
    if (!memory->writeCombined() ||
        !actualCpuBackingUncached(*memory))
        return CommandWriteAssessment::CoherencyUnavailable;
    constexpr size_t header=24,queue_data=848;
    if (OSReadLittleInt32(cpu_,header)==0 || OSReadLittleInt32(cpu_,header+12)!=1024)
        return CommandWriteAssessment::QueueUnavailable;
    uint32_t write=OSReadLittleInt32(cpu_,header+44);
    const uint32_t read=OSReadLittleInt32(cpu_,header+40);
    if (write>=1024 || read>=1024) return CommandWriteAssessment::QueueUnavailable;
    const uint32_t count=uint32_t(bytes/4),aligned=(count+3u)&~3u;
    const uint32_t empty=write>=read?1024u-(write-read):read-write;
    if (empty<=aligned) return CommandWriteAssessment::NoSpace;
    uint32_t i=0;
    for (;i<count;++i) {
        OSWriteLittleInt32(cpu_,queue_data+size_t(write)*4u,OSReadLittleInt32(command,size_t(i)*4u));
        write=(write+1u)%1024u;
    }
    for (;i<aligned;++i) {
        OSWriteLittleInt32(cpu_,queue_data+size_t(write)*4u,0xfafafafa);
        write=(write+1u)%1024u;
    }
    OSSynchronizeIO(); // actual hfi_update_write_idx wmb before index
    OSWriteLittleInt32(cpu_,header+44,write);
    OSSynchronizeIO(); // original wmb before upper caller's actual interrupt
    return CommandWriteAssessment::WriteIndexPublished;
}
}
