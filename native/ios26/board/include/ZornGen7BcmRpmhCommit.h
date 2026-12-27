/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_BCM_RPMH_COMMIT_H
#define ZORN_GEN7_BCM_RPMH_COMMIT_H
#include "ZornGen7NativeIccAggregate.h"
#include "ZornGen7RpmhNativeBatch.h"
namespace ZornGen7Icc {
struct ActualBcmCommandFields {
    NativeBcm *bcm;const volatile uint32_t *address;const volatile uint8_t *vcd;
};
struct ActualVoterRpmhFields {
    const volatile bool *crm_present,*has_amc;
    const volatile uint32_t *tcs_wait;
    const ActualBcmCommandFields *commands;size_t binding_count,binding_capacity;
};
enum class BcmCommitAssessment : uint32_t {
    InputUnavailable,PredecessorUnavailable,NeedsActualCrm,NativeBatchRetained,
    UnconsumedCommandGroups,SourceReturned
};
struct BcmCommitResult {
    BcmCommitAssessment assessment;bool source_return_available;int32_t source_return;
    ZornGen7Rpmh::NativeBatchResult active,wake,sleep;
    ZornGen7Rpmh::NativeBatchInvalidateResult invalidate;
    bool standalone_source_observed,commit_cpu_links_retired;
};
/* Real qcom BCM-voter RPMh branch after SAME actual native BCM aggregation.
 * Root supplies actual voter CRM/AMC/wait metadata and SAME actual CommandDB
 * address/VCD bindings for each genuine BCM,not fabricated register addresses,
 * provider responses or IDs. No transport/default route is selected:CRM true
 * remains unavailable;unknown metadata never means false/hasAMC/source0.
 *
 * Exact stable VCD sort,14-bit X/Y saturation,valid/commit/wait bits and source
 * count grouping generate actual commands from real canonical votes. Source
 *64/10/16 are software array/payload limits,NOT K80 controller/lease geometry.
 * Native batch consumes only first group. A real unconsumed suffix or source
 * grouping beyond those arrays stops forward,retaining all partial state and
 * commands;it is not silently drained,sent later or reported full source0.
 *
 * Genuine ACTIVE return0 (or actual source standalone skip) precedes real
 * batch-cache invalidation,CPU commit-list transition,actual WAKE/SLEEP filter,
 * then actual deferred WAKE and SLEEP batch cache writes. Source final0 means
 * only this conditional voter source call,not PM flush/votes physically applied,
 * ICC provider/clock completion,hardware readiness,owner/free/stop authority.
 * On actual error/unknown approved retain preserves all remaining CPU queues,
 * pending barrier/native requests/cache/borrowed maps and raw outcomes. Native
 * -EBUSY is retained rather than Linux's solver-error ignore/reapply policy.
 * Normal CPU link retirement only after known complete source branch,never
 * a physical-resource free. Domain's whole bandwidth pending barrier remains.
 *
 * THIS object and its three persistent native requests must be actual-owner
 * held/immovable through late IRQ/fault,even after0;never a stack leaf. No new
 * root/service/runtime instance,queue/packet/provider model or native/device
 * API/MMIO/clock/allocator/parser/callback execution occurs in build.
 */
class NativeBcmRpmhCommit final {
public:
    NativeBcmRpmhCommit(BcmAggregation &,ZornGen7Rpmh::NativeBatchController &,const ActualVoterRpmhFields &);
    BcmCommitResult commitActual();
    NativeBcmRpmhCommit(const NativeBcmRpmhCommit &)=delete;
    NativeBcmRpmhCommit &operator=(const NativeBcmRpmhCommit &)=delete;
private:
    BcmAggregation &aggregate_;ZornGen7Rpmh::NativeBatchController &controller_;
    const ActualVoterRpmhFields fields_;bool attempted_=false;BcmCommitResult result_{};
    ZornGen7Rpmh::NativeBatchRequest active_,wake_,sleep_;
    NativeBcm *ordered_[64]{};ZornGen7Rpmh::TcsCommand commands_[64]{};uint32_t groups_[11]{};size_t command_count_=0;
    const ActualBcmCommandFields *binding(NativeBcm *) const;
    bool bindings() const;bool sortAndBuild(uint32_t);void retireCommitCpuLinks();
    bool actualBatchComplete(const ZornGen7Rpmh::NativeBatchResult &);
    void retain(BcmCommitAssessment,const ZornGen7Rpmh::NativeBatchResult *);
};
}
#endif
