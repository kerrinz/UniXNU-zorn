/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7HwschedQueue26.h"
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
#include <string.h>
namespace ZornGen7Hwsched26 {
Receive::Receive(NativeAdrenoMemory *memory,QueueSource source):memory_(memory),source_(source){}
ReadResult Receive::read(F2HQueue kind,uint32_t *output,size_t capacity)
{
    ReadResult result{ReadAssessment::InputUnavailable,0};
    const uint32_t q=uint32_t(kind);const uintptr_t dst=reinterpret_cast<uintptr_t>(output);
    if ((kind!=F2HQueue::Message && kind!=F2HQueue::Debug) ||
        source_!=QueueSource::PinnedHwsched17 || !dst || (dst&3u) ||
        capacity<4 || capacity>1024 || (capacity&3u) || dst>UINTPTR_MAX-(capacity-1)) return result;
    if (!memory_ || !memory_->backed() || memory_->quarantined() || memory_->imported() ||
        memory_->readOnly() || memory_->pooled() || !memory_->deviceReferences()) return result;
    void *cpu=memory_->mapping();const size_t bytes=memory_->bytes();
    const uintptr_t base=reinterpret_cast<uintptr_t>(cpu);
    if (!base || (base&3u) || bytes!=73728 || (bytes&4095u) || bytes>UINT32_MAX ||
        base>UINTPTR_MAX-(bytes-1) || (dst>=base ? dst-base<bytes : base-dst<capacity)) return result;
    if (!memory_->writeCombined() || !actualCpuBackingUncached(*memory_)) {
        result.assessment=ReadAssessment::CoherencyUnavailable;return result;
    }
    // Host-authored layout fields, not active-count/feature/version inference.
    if (OSReadLittleInt32(cpu,0)!=0 || OSReadLittleInt32(cpu,4)!=210 ||
        OSReadLittleInt32(cpu,8)!=6 || OSReadLittleInt32(cpu,12)!=12 || OSReadLittleInt32(cpu,16)!=17) {
        result.assessment=ReadAssessment::QueueUnavailable;return result;
    }
    const size_t header=24u+size_t(q)*48u,data=848u+size_t(q)*4096u;
    if (OSReadLittleInt32(cpu,header)==0 || OSReadLittleInt32(cpu,header+12)!=1024) {
        result.assessment=ReadAssessment::QueueUnavailable;return result;
    }
    uint32_t read=OSReadLittleInt32(cpu,header+40);
    const uint32_t write=OSReadLittleInt32(cpu,header+44);
    if (read>=1024 || write>=1024 || (read&3u)) {
        result.assessment=ReadAssessment::QueueUnavailable;return result;
    }
    if (read==write) {result.assessment=ReadAssessment::Empty;return result;}
    OSSynchronizeIO(); // acquire actual published producer cursor before payload
    memset(output,0,capacity); // original source clearing; only copied words are data
    const uint32_t hdr=OSReadLittleInt32(cpu,data+size_t(read)*4u);
    const uint32_t words=(hdr>>8)&0xffu;
    if (words>capacity/4u) {result.assessment=ReadAssessment::FrameTooLarge;return result;}
    if (!words || (((hdr>>16)&0xfu)==1 && words<2)) {
        result.assessment=ReadAssessment::ShortFrame;return result;
    }
    const uint32_t available=write>=read?write-read:1024u-(read-write);
    const uint32_t padded=(words+3u)&~3u;
    if (padded>available) {result.assessment=ReadAssessment::IncompleteFrame;return result;}
    for (uint32_t i=0;i<words;++i) {
        output[i]=OSReadLittleInt32(cpu,data+size_t(read)*4u);
        read=(read+1u)%1024u;
    }
    read=((read+3u)&~3u)%1024u;
    OSSynchronizeIO(); // actual hfi_update_read_idx mb after payload consumption
    OSWriteLittleInt32(cpu,header+40,read);
    result.assessment=ReadAssessment::FrameCopied;result.words=words;
    return result;
}
}
