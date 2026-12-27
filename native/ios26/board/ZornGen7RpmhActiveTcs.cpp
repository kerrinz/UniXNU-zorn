/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7RpmhActiveTcs.h"
#include <kern/clock.h>
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
namespace ZornGen7Rpmh {
namespace {
struct Layout {uint32_t tcs_stride,command_stride,irq_enable,wait,control,enable,msgid,address,data;};
// Exact MiCode rpmh-rsc.c layout data;actual owner must identify real revision/channel.
constexpr Layout source27{672,20,0x0,0x10,0x14,0x1c,0x30,0x34,0x38};
constexpr Layout source30{672,24,0x0,0x20,0x24,0x2c,0x34,0x38,0x3c};
constexpr Layout source30hw{336,24,0x0,0x20,0x24,0x2c,0x34,0x38,0x3c};
constexpr uint32_t amc_enable=1u<<16,amc_trigger=1u<<24,msg_base=8u|(1u<<16);
static_assert(sizeof(TcsCommand)==12 && alignof(TcsCommand)==4,"Exact3u32 native tcs command fields");
}
ActiveTcsIssue::ActiveTcsIssue(const TcsRegion &region,const ActualTcsFields &fields,ActualLayout layout)
    :region_(region),fields_(fields),layout_(layout){}
bool ActiveTcsIssue::cell(const volatile uint32_t *p)
{
    const uintptr_t at=reinterpret_cast<uintptr_t>(p);
    return at && !(at&3u) && at<=UINTPTR_MAX-3u;
}
bool ActiveTcsIssue::fits(size_t byte) const
{
    const uintptr_t base=reinterpret_cast<uintptr_t>(region_.mapped);
    if (!base || (base&3u) || (byte&3u) || byte<region_.source_byte_origin) return false;
    const size_t at=byte-region_.source_byte_origin;
    return at<=region_.bytes && 4u<=region_.bytes-at && base<=UINTPTR_MAX-at && base+at<=UINTPTR_MAX-3u;
}
uint32_t ActiveTcsIssue::relaxedRead(size_t byte)
{
    const uint32_t value=OSReadLittleInt32(region_.mapped,byte-region_.source_byte_origin);
    ++result_.reads_returned;return value;
}
void ActiveTcsIssue::relaxedWrite(size_t byte,uint32_t value)
{
    OSWriteLittleInt32(region_.mapped,byte-region_.source_byte_origin,value);++result_.stores_returned;
}
bool ActiveTcsIssue::synchronizedWrite(size_t byte,uint32_t value)
{
    OSSynchronizeIO();relaxedWrite(byte,value); // Source writel,not writel_relaxed.
    for (uint32_t remaining=1000000;remaining>0;--remaining) {
        result_.actual_sync_word=relaxedRead(byte);OSSynchronizeIO();
        result_.actual_sync_word_available=true;++result_.sync_poll_reads_returned;
        if (result_.actual_sync_word==value) {++result_.sync_updates_returned;return true;}
        delay_for_interval_with_leeway(1,0,1000);++result_.delays_returned;
    }
    result_.assessment=IssueAssessment::ControlReadbackNotObserved;return false;
}
IssueResult ActiveTcsIssue::beginActualSynchronousActive(const TcsCommand *commands,uint32_t count)
{return beginActualActive(commands,count,true,false);}
IssueResult ActiveTcsIssue::beginActualAsynchronousActive(const TcsCommand *commands,uint32_t count,bool borrowed)
{return beginActualActive(commands,count,false,borrowed);}
IssueResult ActiveTcsIssue::beginActualActive(const TcsCommand *commands,uint32_t count,bool synchronous,bool borrowed)
{
    if (attempted_) return result_;attempted_=true;
    const Layout *l=nullptr;
    switch (layout_) {
    case ActualLayout::Source2_7:l=&source27;break;
    case ActualLayout::Source3_0:l=&source30;break;
    case ActualLayout::Source3_0HardwareChannel:l=&source30hw;break;
    default:return result_;
    }
    constexpr uint64_t aif=(uint64_t(1)<<6)|(uint64_t(1)<<7)|(uint64_t(1)<<8);
    if ((__builtin_arm_rsr64("DAIF")&aif)!=0) {
        result_.assessment=IssueAssessment::IrqContextUnavailable;return result_;
    }
    if (!cell(fields_.actual_reserved_index) || !cell(fields_.actual_total_tcs) ||
        !cell(fields_.actual_commands_per_tcs)) return result_;
    const uint32_t index=__atomic_load_n(fields_.actual_reserved_index,__ATOMIC_RELAXED);
    const uint32_t total=__atomic_load_n(fields_.actual_total_tcs,__ATOMIC_RELAXED);
    const uint32_t capacity=__atomic_load_n(fields_.actual_commands_per_tcs,__ATOMIC_RELAXED);
    // IRQ is u32;native NCPT is5-bit hardware data,request payload bound is separately16.
    if (!total || index>=total || index>=32u || !capacity || capacity>31u || !count || count>16u || count>capacity) return result_;
    const uintptr_t at=reinterpret_cast<uintptr_t>(commands);const size_t bytes=size_t(count)*sizeof(TcsCommand);
    if (!at || at%alignof(TcsCommand) || at>UINTPTR_MAX-(bytes-1u)) return result_;
    const size_t base=size_t(l->tcs_stride)*index;
    const size_t wait=base+l->wait,control=base+l->control,enable=base+l->enable;
    if (!fits(l->irq_enable) || !fits(wait) || !fits(control) || !fits(enable)) return result_;
    for (uint32_t i=0;i<count;++i) {
        const size_t cmd=base+size_t(l->command_stride)*i;
        if (!fits(cmd+l->msgid) || !fits(cmd+l->address) || !fits(cmd+l->data)) return result_;
    }
    retained_commands_=commands;retained_count_=count;
    if (!synchronizedWrite(enable,0) || !synchronizedWrite(wait,0)) return result_;
    // Exact global wait_for_compl OR borrowed WAKE condition,not cmd.wait.
    const uint32_t irq=relaxedRead(l->irq_enable),irq_bit=uint32_t(1)<<index;
    relaxedWrite(l->irq_enable,(synchronous || borrowed)?(irq|irq_bit):(irq&~irq_bit));
    result_.irq_mask_store_returned=true;
    uint32_t complete=relaxedRead(wait),enabled=0;
    for (uint32_t i=0;i<count;++i) {
        const TcsCommand &cmd=retained_commands_[i];const size_t slot=base+size_t(l->command_stride)*i;
        enabled|=uint32_t(1)<<i;complete|=cmd.wait<<i;
        const uint32_t msg=msg_base|((synchronous || cmd.wait)?(1u<<8):0u);
        relaxedWrite(slot+l->msgid,msg);relaxedWrite(slot+l->address,cmd.addr);relaxedWrite(slot+l->data,cmd.data);
        ++result_.command_triples_returned;
    }
    relaxedWrite(wait,complete);enabled|=relaxedRead(enable);relaxedWrite(enable,enabled);
    uint32_t actual_control=relaxedRead(control);
    actual_control&=~amc_trigger;if (!synchronizedWrite(control,actual_control)) return result_;
    actual_control&=~amc_enable;if (!synchronizedWrite(control,actual_control)) return result_;
    actual_control=amc_enable;if (!synchronizedWrite(control,actual_control)) return result_;
    relaxedWrite(control,actual_control|amc_trigger);result_.trigger_store_returned=true;
    result_.assessment=IssueAssessment::TriggerStoreReturnedNeedsActualCompletion;
    return result_; // No full send/voltage/native-RPMh return0 or fabricated ACK.
}
}
