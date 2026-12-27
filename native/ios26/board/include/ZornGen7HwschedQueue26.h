/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include "Adreno740/NativeAdrenoMemory.h"
class ZornGen7HwschedBuffers26;
namespace ZornGen7Hwsched26 {
// Independent current26 implementation reused from the original17-queue source.
// Source4KiB ring units are independent of actual CPU backing4/16KiB. All
// active accesses require genuinely noncacheable WHOLE CPU backing pages;
// checking never changes page attributes or supplies an alias/ownership lease.
inline constexpr uint32_t hwschedBigIbRequestBytes=2000*(sizeof(uint64_t)+sizeof(uint32_t));
inline constexpr uint32_t hwschedQueueRequestBytes=24+17*48+16+4096*17;
enum class QueueSource : uint32_t {Unknown,PinnedHwsched17};
struct QueueInputs {NativeAdrenoMemory *actual_hfi_memory;uint32_t actual_hfi_gmu_address;QueueSource source;};
enum class QueueAssessment : uint32_t {InputUnavailable,NativeFailure,SourceTablePrepared,SourceIndicesReset};
enum class QueueStage : uint32_t {Inputs,InitialTable,InitialPublication,AcquireForReset,ResetIndices,ResetPublication,Returned,AcquireRetainedTable,RetainedLayout};
struct QueueResult {QueueAssessment assessment;QueueStage stage;uint32_t native_status_available;IOReturn native_status;};
enum class CommandWriteAssessment : uint32_t {InputUnavailable,QueueUnavailable,CoherencyUnavailable,NoSpace,WriteIndexPublished};
// A read-only check against actual NativeAdrenoQueryCpuPages/pmap cache attrs.
// It does not call a cache setter,reassert API or legacy CPU4K query.
bool actualCpuBackingUncached(NativeAdrenoMemory &);
class Queues final {
    friend class ::ZornGen7HwschedBuffers26;
public:
    explicit Queues(const QueueInputs &);
    // Only before actual GMU access. Actual owner pins same epoch/objects.
    QueueResult initializeBeforeGmuAccess();
    QueueResult admitRetainedBeforeGmuAccess();
    // Actual quiescence of the same producer/consumer is mandatory;this method
    // does not prove it. No failure retry/reset/cleanup or hardware grant.
    QueueResult resetBeforeHfiControl();
    CommandWriteAssessment writeCommandRaw(const uint32_t *,size_t actual_bytes);
    Queues(const Queues &)=delete;Queues &operator=(const Queues &)=delete;
private:
    QueueInputs inputs_;bool init_attempted_=false,reset_attempted_=false;
    void *cpu_=nullptr;size_t actual_bytes_=0;
    QueueResult init_{QueueAssessment::InputUnavailable,QueueStage::Inputs,0,0};
    QueueResult reset_{QueueAssessment::InputUnavailable,QueueStage::Inputs,0,0};
    bool preflight(bool require_same);
};
enum class F2HQueue : uint32_t {Message=1,Debug=2};
enum class ReadAssessment : uint32_t {InputUnavailable,QueueUnavailable,CoherencyUnavailable,Empty,IncompleteFrame,FrameTooLarge,ShortFrame,FrameCopied};
struct ReadResult {ReadAssessment assessment;size_t words;};
// Same sole-consumer owner gate/epoch is required;output capacity is bytes and
// actual returned length dwords. No fabricated ACK,completion or packet peer.
class Receive final {
public:
    Receive(NativeAdrenoMemory *,QueueSource);
    ReadResult read(F2HQueue,uint32_t *actual_output,size_t capacity_bytes);
    Receive(const Receive &)=delete;Receive &operator=(const Receive &)=delete;
private:
    NativeAdrenoMemory *memory_;const QueueSource source_;
};
}
