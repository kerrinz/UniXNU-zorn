/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_NATIVE_ICC_VOTER_OPERATION_H
#define ZORN_GEN7_NATIVE_ICC_VOTER_OPERATION_H
#include "ZornGen7BcmRpmhCommit.h"
namespace ZornGen7Icc {
enum class VoterOperationKind : uint32_t { InitialKeepalive,QosProxyAcquire,QosProxyRecommit };
enum class VoterOperationAssessment : uint32_t {
    InputUnavailable,PredecessorUnavailable,FactoryRetained,AggregateRetained,CommitRetained,SourceReturned
};
struct VoterOperationResult {
    VoterOperationAssessment assessment;
    bool source_return_available;int32_t source_return;
    AggregateResult aggregate;BcmCommitResult commit;
    bool temporary_keepalive_stored,original_keepalive_restored,domain_barrier_retired;
};
// Source bcm_init and enable/disable_qos_deps commit a real BCM without a
// bandwidth path. This actor uses the SAME canonical domain/voter/node queues
// and concrete RPMh transport. It creates no dummy path/request or fake peer.
// The mutable keepalive cell must be this actual BCM's own retained cell;
// qos_proxy_needed is source-derived metadata owned by the concrete root.
// Source metadata restoration is not an unvote/resource release or retry.
// No normal clock disable is inferred: the QoS owner must finish its actual
// MMIO/clock-release sequence before invoking the normal recommit operation.
// Failure/unknown retains the domain barrier and all transactions/requests.
class NativeBcmVoterOperation final {
public:
    class Owner;
    NativeBcmVoterOperation(const NativeBcmVoterOperation &)=delete;
    NativeBcmVoterOperation &operator=(const NativeBcmVoterOperation &)=delete;
private:
    friend class BcmAggregation;
    NativeBcmVoterOperation(NativeBcm &,ZornGen7Rpmh::NativeBatchController &,
        const ActualVoterRpmhFields &,volatile bool *actual_mutable_keepalive,
        const volatile bool *actual_source_qos_proxy_needed,VoterOperationKind);
    VoterOperationResult run();
    NativeBcm &bcm_;volatile bool *const keepalive_;
    const volatile bool *const qos_needed_;const VoterOperationKind kind_;
    bool attempted_=false,queued_=false;
    BcmAggregation aggregate_;NativeBcmRpmhCommit commit_;VoterOperationResult result_{};
};
// Concrete per-BCM lifetime holder. Its owning native root pins this owner and
// source metadata before any operation. All transaction storage is linked before
// real aggregation/IRQ transport; no destructor or failed-operation cleanup.
class NativeBcmVoterOperation::Owner final {
public:
    Owner(NativeBcm &,ZornGen7Rpmh::NativeBatchController &,const ActualVoterRpmhFields &,
        volatile bool *actual_mutable_keepalive,const volatile bool *actual_source_qos_proxy_needed);
    VoterOperationResult initializeKeepalive();
    VoterOperationResult acquireQosProxy();
    // Source normal transition only after this owner's actual acquire returned0.
    // This low-level voter step is not a proof that QoS or clock release finished.
    VoterOperationResult recommitAfterNormalQosUse();
    Owner(const Owner &)=delete;Owner &operator=(const Owner &)=delete;
private:
    struct Transaction;
    NativeBcm &bcm_;ZornGen7Rpmh::NativeBatchController &controller_;
    const ActualVoterRpmhFields fields_;volatile bool *const keepalive_;
    const volatile bool *const qos_needed_;
    Transaction *transactions_=nullptr;
    bool initialized_=false,acquired_=false,recommitted_=false,stopped_=false;
    VoterOperationResult perform(VoterOperationKind);
};
}
#endif
