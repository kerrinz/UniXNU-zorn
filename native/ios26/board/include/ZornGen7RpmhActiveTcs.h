/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_RPMH_ACTIVE_TCS_H
#define ZORN_GEN7_RPMH_ACTIVE_TCS_H
#include <stdint.h>
#include <stddef.h>
namespace ZornGen7Rpmh {
/* RPMh DRV TCS region,NOT the GMU's separately programmed PDC/RSCC mapping.
 * Actual native owner must supply already mapped current TCS base and source
 * layout observed from its real DRV revision/channel inputs. No K80 physical
 * address,DRV/channel/TCS route/geometry/reservation policy supplied here.
 */
struct TcsRegion {volatile void *mapped;size_t bytes;uint32_t source_byte_origin;};
enum class ActualLayout : uint32_t { Unknown,Source2_7,Source3_0,Source3_0HardwareChannel };
struct TcsCommand {uint32_t addr,data,wait;}; // Exact tcs.h,wait is u32 NOT bool.
/* Real SAME native RSC owner's current reserved slot/config fields. Borrowing
 * these cells/shape/source enum is not a reservation/lease or ownership proof.
 * Owner must actually finish collision/solver checks,record this exact pending
 * sync request under its native gate and retain slot,all commands/IRQ/maps and
 * owner references until separately observed completion. No slot is chosen,
 * claimed,reused,freed or borrowed from wake by this source.
 */
struct ActualTcsFields {
    const volatile uint32_t *actual_reserved_index,*actual_total_tcs,*actual_commands_per_tcs;
};
enum class IssueAssessment : uint32_t {
    InputUnavailable,IrqContextUnavailable,ControlReadbackNotObserved,
    TriggerStoreReturnedNeedsActualCompletion
};
struct IssueResult {
    IssueAssessment assessment;
    uint32_t reads_returned,stores_returned,sync_poll_reads_returned,delays_returned;
    uint32_t sync_updates_returned,command_triples_returned;
    bool irq_mask_store_returned,trigger_store_returned;
    bool actual_sync_word_available;uint32_t actual_sync_word;
};
/* Actual ACTIVE_ONLY source issue slice. Public strict synchronous entry is
 * retained. Private async entry belongs only to actual persistent native async
 * request,whose real channel ACTIVE.num_tcs snapshot determines borrowed wake.
 * Async clears IRQ for dedicated ACTIVE,sets it only for genuine borrowed WAKE;
 * cmd.wait affects command response bits and wait mask,NOT global completion
 * wait or dedicated ACTIVE IRQ selection. No false completed return. Regulator
 * voltage increases select real rpmh_write;its source frame fixes global
 * wait_for_compl=true. Async/sleep/wake cache requests are NOT converted into
 * sync requests or skipped. Actual producer/caller must distinguish them.
 * This emits REAL native TCS stores,not a packet/provider/ACK/queue model.
 * No request/resource/address/value fixture or active instance exists in build.
 *
 * Actual owner must already establish powered DRV/TCS maps,current source
 * revision/channel/layout and exclusive normal sleepable native sender gate,
 * reserve this real idle slot without address conflicts/solver activity,link
 * THIS same persistent actual sync request and install/retain real IRQ/completion
 * consumers. Source table/field/extent checks confer none of these obligations.
 * Source CMD12byte/16payload and IRQ32bit encoding limits are software wire
 * domains,not a selected K80 TCS bank/channel count or resource permission.
 * Commands must be actual immutable native regulator/CommandDB-derived data;
 * addresses are used verbatim,never generated from DT names or guessed bases.
 *
 * Exact order:clear selected CMD_ENABLE then CMD_WAIT with write/readback;
 * OR real IRQ enable bit (sync path always requires IRQ);source wait mask read;
 * write each MSGID/ADDR/DATA triple;publish wait mask then OR enable mask;
 * actual CONTROL read,clear trigger/readback,clear AMC-enable/readback,write
 * AMC-enable-only/readback,then relaxed trigger store. No extra final read or
 * false request-complete/voltage-applied status from posted trigger/store0.
 * Actual completion IRQ/cache/ref/lifecycle remains required after return.
 *
 * Sync store preserves source1,000,000 immediate-read/delay-after-each-miss
 * iterations,including final delay,without a new clock/timeout policy. Native
 * delay1us/zero-leeway is not a hard1s wall bound. Source log-only nonobservation
 * cannot provide a Darwin success:approved startup single-attempt stop/retain
 * returns exact last raw word and stops before next mutation,no fabricated
 * Linux errno,panic,cleanup/slot release/untrigger/reset/retry/unmap/free.
 * Native relaxed/barrered IO distinction retained;MMIO nonreturn yields no fake
 * status. No target/native/IRQ/MMIO/regulator/parser/model/device operation
 * executes in build;no provider/caller/component or owner authority installed.
 */
class AsynchronousRequest;
class ActiveTcsIssue final {
public:
    ActiveTcsIssue(const TcsRegion &,const ActualTcsFields &,ActualLayout);
    IssueResult beginActualSynchronousActive(const TcsCommand *actual_commands,uint32_t actual_count);
    ActiveTcsIssue(const ActiveTcsIssue &)=delete;ActiveTcsIssue &operator=(const ActiveTcsIssue &)=delete;
private:
    friend class AsynchronousRequest;
    IssueResult beginActualAsynchronousActive(const TcsCommand *,uint32_t,bool actual_borrowed_wake);
    IssueResult beginActualActive(const TcsCommand *,uint32_t,bool synchronous,bool actual_borrowed_wake);
    const TcsRegion region_;
    const ActualTcsFields &fields_;
    const ActualLayout layout_;
    bool attempted_=false;
    IssueResult result_{};
    const TcsCommand *retained_commands_=nullptr;uint32_t retained_count_=0;
    static bool cell(const volatile uint32_t *);
    bool fits(size_t) const;
    uint32_t relaxedRead(size_t);
    void relaxedWrite(size_t,uint32_t);
    bool synchronizedWrite(size_t,uint32_t);
};
}
#endif
