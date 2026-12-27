/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7HwschedQueue26.h"
#include <libkern/OSByteOrder.h>
#include <libkern/OSAtomic.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <vm/vm_map.h>
#include <vm/memory_types.h>
extern "C" unsigned int pmap_cache_attributes(ppnum_t);
extern "C" uint64_t gPhysBase,gPhysSize;
#include <string.h>
namespace ZornGen7Hwsched26 {
namespace {
constexpr size_t queue_count=17,header_bytes=24,queue_header_bytes=48;
constexpr size_t table_bytes=header_bytes+queue_count*queue_header_bytes;
constexpr size_t queue_start=(table_bytes+15u)&~size_t(15);
constexpr size_t request_bytes=table_bytes+16+4096*queue_count;
constexpr size_t native_min_bytes=(request_bytes+4095u)&~size_t(4095);
constexpr uint32_t queueType(uint32_t index)
{
    const uint32_t priority = index <= 6 ? 0 : index <= 10 ? 1 : index <= 13 ? 2 : index <= 15 ? 3 : 4;
    return index | (priority << 8);
}
}
// Reuse the current26 backend's whole-CPU-page validation and query semantics.
// Query only: unlike NativeAdrenoReassertWriteCombined no attribute is changed.
bool actualCpuBackingUncached(NativeAdrenoMemory &memory)
{
    NativeAdrenoCpuView view{};NativeAdrenoCpuState cpu{};
    if(!memory.writeCombined() || !memory.cpuView(&view) || !view.spans || !view.count ||
       NativeAdrenoQueryCpuPages(&cpu)!=kIOReturnSuccess || cpu.kernel_page_bytes!=memory.cpuPageBytes() ||
       (cpu.kernel_page_bytes!=4096 && cpu.kernel_page_bytes!=16384) || view.bytes!=memory.ownedBytes())return false;
    const uint64_t page=cpu.kernel_page_bytes,mask=page-1;uint64_t total=0;
    for(size_t i=0;i<view.count;++i) {
        const auto &span=view.spans[i];
        if(!span.bytes || ((span.offset|span.physical|span.bytes)&mask) || span.offset!=total ||
           span.physical>UINT64_MAX-span.bytes || span.physical<gPhysBase ||
           span.physical+span.bytes-gPhysBase>gPhysSize || span.bytes>UINT64_MAX-total ||
           uint64_t(ppnum_t((span.physical+span.bytes-page)>>cpu.cpu_page_shift))!=
             ((span.physical+span.bytes-page)>>cpu.cpu_page_shift))return false;
        total+=span.bytes;
        for(uint64_t offset=0;offset<span.bytes;offset+=page) {
            const ppnum_t pn=ppnum_t((span.physical+offset)>>cpu.cpu_page_shift);
            if((pmap_cache_attributes(pn)&VM_WIMG_MASK)!=VM_WIMG_WCOMB)return false;
        }
    }
    return total==view.bytes;
}
Queues::Queues(const QueueInputs &inputs):inputs_(inputs){}
bool Queues::preflight(bool require_same)
{
    if (inputs_.source!=QueueSource::PinnedHwsched17) return false;
    auto *memory=inputs_.actual_hfi_memory;
    if (!memory || !memory->backed() || memory->quarantined() || memory->imported() ||
        memory->readOnly() || memory->pooled() || !memory->deviceReferences() ||
        !memory->descriptor() || memory->ownedBytes()!=NativeAdrenoMemory::backingBudget(memory->bytes()) ||
        memory->descriptor()->getLength()!=memory->ownedBytes() || !actualCpuBackingUncached(*memory)) return false;
    void *cpu=memory->mapping();const size_t bytes=memory->bytes();
    const uintptr_t base=reinterpret_cast<uintptr_t>(cpu);
    if (!base || (base&3u) || bytes!=native_min_bytes || (bytes&4095u) ||
        bytes>UINT32_MAX || base>UINTPTR_MAX-(bytes-1) ||
        uint64_t(inputs_.actual_hfi_gmu_address)+bytes>(uint64_t(1)<<32)) return false;
    if (require_same) return cpu_==cpu && actual_bytes_==bytes;
    cpu_=cpu;actual_bytes_=bytes;return true;
}
QueueResult Queues::initializeBeforeGmuAccess()
{
    if (init_attempted_) return init_;
    init_attempted_=true;
    if (!preflight(false)) return init_;
    init_.stage=QueueStage::InitialTable;
    memset(cpu_,0,table_bytes); // original table initializer, not queue payload clearing
    OSWriteLittleInt32(cpu_,4,uint32_t(table_bytes/4));
    OSWriteLittleInt32(cpu_,8,uint32_t(header_bytes/4));
    OSWriteLittleInt32(cpu_,12,uint32_t(queue_header_bytes/4));
    OSWriteLittleInt32(cpu_,16,uint32_t(queue_count));
    OSWriteLittleInt32(cpu_,20,uint32_t(queue_count));
    for (uint32_t i=0;i<queue_count;++i) {
        const size_t at=header_bytes+i*queue_header_bytes;
        OSWriteLittleInt32(cpu_,at,1);
        OSWriteLittleInt32(cpu_,at+4,inputs_.actual_hfi_gmu_address+uint32_t(queue_start+i*4096));
        OSWriteLittleInt32(cpu_,at+8,queueType(i)); // original rtype/stype0
        OSWriteLittleInt32(cpu_,at+12,1024); // source queue_size is dwords
    }
    init_.stage=QueueStage::InitialPublication;
    OSSynchronizeIO();
    init_.native_status=inputs_.actual_hfi_memory->publishForDevice(0,4096,true,true);
    OSSynchronizeIO();
    init_.native_status_available=1;
    if (init_.native_status!=kIOReturnSuccess) {init_.assessment=QueueAssessment::NativeFailure;return init_;}
    init_.stage=QueueStage::Returned;
    init_.assessment=QueueAssessment::SourceTablePrepared;
    return init_;
}
QueueResult Queues::admitRetainedBeforeGmuAccess()
{
    if (init_attempted_) return init_;
    init_attempted_ = true;
    if (!preflight(false)) return init_;

    init_.stage = QueueStage::AcquireRetainedTable;
    init_.native_status = inputs_.actual_hfi_memory->acquireDeviceWrites(0, 4096);
    init_.native_status_available = 1;
    if (init_.native_status != kIOReturnSuccess) {
        init_.assessment = QueueAssessment::NativeFailure;
        return init_;
    }

    OSSynchronizeIO();
    init_.stage = QueueStage::RetainedLayout;
    if (OSReadLittleInt32(cpu_, 0) != 0 || OSReadLittleInt32(cpu_, 4) != table_bytes / 4 ||
        OSReadLittleInt32(cpu_, 8) != header_bytes / 4 || OSReadLittleInt32(cpu_, 12) != queue_header_bytes / 4 ||
        OSReadLittleInt32(cpu_, 16) != queue_count)
        return init_;
    for (uint32_t i = 0; i < queue_count; ++i) {
        const size_t at = header_bytes + i * queue_header_bytes;
        const uint32_t start = inputs_.actual_hfi_gmu_address + uint32_t(queue_start + i * 4096);
        if (OSReadLittleInt32(cpu_, at + 4) != start || OSReadLittleInt32(cpu_, at + 8) != queueType(i) ||
            OSReadLittleInt32(cpu_, at + 12) != 1024)
            return init_;
    }

    init_.stage = QueueStage::Returned;
    init_.assessment = QueueAssessment::SourceTablePrepared;
    return init_;
}
QueueResult Queues::resetBeforeHfiControl()
{
    if (reset_attempted_) return reset_;
    reset_attempted_=true;
    if (init_.assessment!=QueueAssessment::SourceTablePrepared || !preflight(true)) return reset_;
    reset_.stage=QueueStage::AcquireForReset;
    reset_.native_status=inputs_.actual_hfi_memory->acquireDeviceWrites(0,4096);
    reset_.native_status_available=1;
    if (reset_.native_status!=kIOReturnSuccess) {reset_.assessment=QueueAssessment::NativeFailure;return reset_;}
    OSSynchronizeIO();
    reset_.stage=QueueStage::ResetIndices;
    for (size_t i=0;i<queue_count;++i) {
        const size_t at=header_bytes+i*queue_header_bytes;
        if (OSReadLittleInt32(cpu_,at)==0) continue;
        OSWriteLittleInt32(cpu_,at+40,OSReadLittleInt32(cpu_,at+44));
    }
    reset_.stage=QueueStage::ResetPublication;
    OSSynchronizeIO();
    reset_.native_status=inputs_.actual_hfi_memory->publishForDevice(0,4096,true);
    OSSynchronizeIO();
    if (reset_.native_status!=kIOReturnSuccess) {reset_.assessment=QueueAssessment::NativeFailure;return reset_;}
    reset_.stage=QueueStage::Returned;
    reset_.assessment=QueueAssessment::SourceIndicesReset;
    return reset_;
}
static_assert(table_bytes==840 && queue_start==848 && request_bytes==hwschedQueueRequestBytes && request_bytes==70488 &&
    hwschedBigIbRequestBytes==24000 && native_min_bytes==73728,
    "Pinned hwsched table, byte/dword and GPU4KiB logical units independent of CPU backing");
static_assert(sizeof(size_t)==8 && sizeof(IOReturn)==4,"Selected native widths");
}
