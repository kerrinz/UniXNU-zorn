/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_NATIVE_ICC_PROVIDER_H
#define ZORN_GEN7_NATIVE_ICC_PROVIDER_H
#include "ZornGen7BcmRpmhCommit.h"
#include "ZornGen7NativeCcfParentMigration.h"
namespace ZornGen7Hfi {class AxiBandwidthRequest;}
namespace ZornGen7ColdBoot {class HwschedRunningBandwidthBackend;}
namespace ZornGen7Smmu {class ControllerPower;}
namespace ZornGen7Icc {
/* Genuine native clk consumer/lifecycle binding from actual registration/get.
 * The source node's nullable clock CELL chooses its actual conditional branch;
 * missing cells are not NULL providers. Nonnull clock requires matching real
 * registered rate/lifecycle/CCF framework and pinned get/put/ref lifetimes.
 * No public object/address getter,clock result,success callback or instance.
 */
class NativeIccClock final {
public:
    NativeIccClock(const ZornGen7Clock::ActualClockRateConsumer &,
        const ZornGen7Clock::ActualClockParentFramework &,
        ZornGen7Clock::NativeCcfPrepareNode *const *actual_lifecycle);
    NativeIccClock(const NativeIccClock &)=delete;NativeIccClock &operator=(const NativeIccClock &)=delete;
private:
    friend class NativeConstraintApplication;
    const ZornGen7Clock::ActualClockRateConsumer &consumer_;
    const ZornGen7Clock::ActualClockParentFramework &framework_;
    ZornGen7Clock::NativeCcfPrepareNode *const *const lifecycle_;
    bool binding() const;
};
struct ActualNodeProviderFields {
    const volatile uint16_t *scale_numerator,*scale_denominator;
    NativeIccClock *const *clock;
    const volatile bool *toggle_clock;volatile bool *clock_enabled;
};
struct ActualProviderVoterBinding {
    NativeVoter *const *voter;
    ZornGen7Rpmh::NativeBatchController *controller;
    const ActualVoterRpmhFields *transport;
};
struct ActualProviderFields {
    const volatile bool *inter_set;
    const volatile size_t *num_voters;
    const ActualProviderVoterBinding *voters;size_t voters_capacity;
};
enum class NativeProviderOps : uint32_t {Unknown,MiCodeQcomRpmh};
class NativeProvider final {
public:
    NativeProvider(NativeDomain &,NativeProviderOps actual_registered_source_ops,const ActualProviderFields &);
    NativeProvider(const NativeProvider &)=delete;NativeProvider &operator=(const NativeProvider &)=delete;
private:
    friend class NativeDomain;friend class NativeConstraintApplication;
    NativeDomain &domain_;const NativeProviderOps ops_;const ActualProviderFields fields_;
    bool linked_=false;NativeProvider *domain_next_=nullptr;
};
enum class IccApplyAssessment : uint32_t {
    InputUnavailable,PredecessorUnavailable,FactoryRetained,ClockRetained,BcmRetained,SourceReturned
};
struct IccApplyResult {
    IccApplyAssessment assessment;bool source_return_available;int32_t source_return;
};
/* Real ICC aggregate+apply_constraints/qcom_icc_set caller. Holds SAME actual
 * domain gate from stage through ordered provider calls. Source first/crossing
 * skip/inter_set and initial -EINVAL remain. Dispatch uses NEXT provider ops;
 * qcom callback selects PREVIOUS node and that node's OWN provider,including
 * an actual inter-provider pair. No assumed same-provider shortcut or stub.
 * Actual u32 multiply-before-divide,optional real clock and source voters are
 * consumed in order. Actual clock pointer NULL alone skips clock;unknown is
 * never absent. Genuine CCF set->prepare->enable or disable->unprepare finish
 * before clock_enabled publication and any BCM commit. No fake clock outcome.
 *
 * Extra native CPU call frames are genuinely failable IOMallocZero,aligned and
 * linked into THIS actual owner BEFORE callbacks/IRQ submission. No fabricated
 * -ENOMEM at this additional allocation point;failure is raw unavailable and
 * retained. Full real lower objects/results remain private,pinned/immovable
 * through late IRQ/fault even after0. No destructor/free/rollback/reapply/retry.
 * THIS application itself must be held by actual native root,never transient.
 * Source errors ignored by Linux void/rate/voter wrappers instead stop under
 * existing approved retain variant. No optional source logger/trace is added.
 *
 * Only every actual source provider call0 permits source whole-call0 and CPU
 * bandwidth pending-barrier retirement. Counts/registration/pointer identity/
 * locks/source return do not establish hardware/owner/power/stop/free leases.
 * Actual graph/path construction/provider users/ALL consumers,real native
 * clock get/put/source metadata,CRM/CommandDB/group admission/PM flush/board/
 * security/SMMU/IRQ/ref/stack/root still required. Unknown ops/CRM stay unknown.
 * No complete GPU backend/service/runtime instance is selected or created.
 * Build executes no native/API/allocator/clock/MMIO/provider/model/device code.
 */
class NativeConstraintApplication final {
public:
    class Owner;
    explicit NativeConstraintApplication(BandwidthChange &);
    IccApplyResult run();
    NativeConstraintApplication(const NativeConstraintApplication &)=delete;
    NativeConstraintApplication &operator=(const NativeConstraintApplication &)=delete;
private:
    struct Allocation;struct CallFrame;struct ClockFrame;struct VoterFrame;
    BandwidthChange &change_;NativeDomain &domain_;bool attempted_=false;
    Allocation *allocations_=nullptr;CallFrame *calls_=nullptr;IccApplyResult result_{};
    void *allocate(size_t,size_t);
    void retain(IccApplyAssessment,bool=false,int32_t=0);
    bool provider(NativeProvider *) const;
    bool setNode(NativeNode &);
    bool clock(CallFrame &,NativeIccClock &,const ActualNodeProviderFields &,uint32_t);
    bool voters(CallFrame &,NativeProvider &);
};
/* Concrete failable per-occurrence ownership for SAME native path. Root pins
 * this owner and all transaction/application/native-request frames forever
 * until a separately established retirement contract;there is no destructor,
 * successful allocator/getter/handle or caller-supplied completion operation.
 */
class NativeConstraintApplication::Owner final {
public:
    explicit Owner(NativePath &);
    IccApplyResult setActualBandwidth(uint32_t actual_avg_kbps,uint32_t actual_peak_kbps);
    Owner(const Owner &)=delete;Owner &operator=(const Owner &)=delete;
private:
    friend class ZornGen7Hfi::AxiBandwidthRequest;
    friend class ZornGen7ColdBoot::HwschedRunningBandwidthBackend;
    friend class ZornGen7Smmu::ControllerPower;
    struct Transaction;
    NativePath &path_;NativeDomain &domain_;Transaction *transactions_=nullptr;bool stopped_=false;
};
}
#endif
