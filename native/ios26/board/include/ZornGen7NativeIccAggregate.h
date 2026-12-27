/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_NATIVE_ICC_AGGREGATE_H
#define ZORN_GEN7_NATIVE_ICC_AGGREGATE_H
#include <IOKit/IOLocks.h>
#include <stdint.h>
#include <stddef.h>
namespace ZornGen7Icc {
// Exact same-pin qcom,icc.h software buckets/tags,not K80 bus geometry.
inline constexpr size_t SourceBucketCount=5;
inline constexpr uint32_t SourceTagAlways=7,SourceTagPerfMode=1u<<8;
class NativeDomain;class NativeNode;class NativeRequest;class NativePath;
class NativeVoter;class NativeBcm;class BandwidthChange;class BcmAggregation;
class NativeBcmVoterOperation;
class NativeBcmRpmhCommit;
class NativeProvider;class NativeConstraintApplication;struct ActualNodeProviderFields;
struct ActualNodeFields {
    const volatile uint32_t *init_avg,*init_peak;
    const volatile uint16_t *buswidth,*channels;
    NativeBcm *const *bcms;size_t bcm_capacity;
    const volatile size_t *num_bcms;
    NativeProvider *provider;const ActualNodeProviderFields *provider_fields;
};
struct ActualBcmFields {
    NativeNode *const *nodes;size_t node_capacity;
    const volatile size_t *num_nodes;
    const volatile uint32_t *enable_mask,*perf_mode_mask,*unit;
    const volatile uint16_t *width;
    const volatile uint64_t *vote_scale;
    const volatile bool *keepalive,*keepalive_early;
};
enum class TagAssessment : uint32_t {InputUnavailable,PendingProviderSet,ActualRequestTagsStored,ActualNullPathSourceNoop};
struct TagResult {TagAssessment assessment;};
enum class AggregateAssessment : uint32_t {
    InputUnavailable,PendingProviderSet,RetainedUncertainty,
    ActualRequestsAggregatedNeedsProviderSet,ActualBcmVotesNeedNativeTransport
};
struct AggregateResult {AggregateAssessment assessment;};
/* Canonical CPU ICC request/node/BCM state,NOT a Linux layout,resource model,
 * hardware provider or supplied successful peer. Actual native root must bind
 * the genuine graph,path construction/provider users,normalized metadata and
 * ALL actual shared requests to this SAME domain gate. No graph/DT/node ID,
 * init floor,width/channel,CommandDB,keepalive or voter init value is supplied.
 * Pointer/count/identity/lock checks do not establish hardware/owner leases.
 *
 * This implements tag mutation and the real core/qcom aggregation prefix.
 * BandwidthChange retains a pending owner across its prefix return:other tag,
 * path or bandwidth mutation cannot interleave before actual provider set.
 * It never calls itself icc_set_bw success or releases that pending barrier.
 * Actual provider scaling/optional clocks,ordered apply_constraints,BCM native
 * transport/CRM/RPMh and terminal publication remain required. Unknown/failed
 * prefix retains partial state;no Linux rollback/reapply,free or retry.
 * No instances/fixtures or native/API/allocator/clock/MMIO/device execution.
 */
class NativeDomain {
protected:
    NativeDomain(IORecursiveLock *actual_shared_gate,const volatile bool *actual_synced_state);
    // Actual-root CPU membership only;not a provider registration/icc_get proof.
    bool attachActualNode(NativeNode &);
    bool attachActualVoter(NativeVoter &);
    bool attachActualProvider(NativeProvider &);
    bool attachActualRequests(NativePath &);
    ~NativeDomain()=default;
public:
    NativeDomain(const NativeDomain &)=delete;
    NativeDomain &operator=(const NativeDomain &)=delete;
private:
    friend class NativePath;friend class BandwidthChange;friend class BcmAggregation;
    friend class NativeBcmRpmhCommit;friend class NativeBcmVoterOperation;
    friend class NativeConstraintApplication;
    IORecursiveLock *const gate_;const volatile bool *const synced_;
    NativeNode *nodes_=nullptr;NativeVoter *voters_=nullptr;
    BandwidthChange *pending_=nullptr;bool forward_stopped_=false;
    NativeBcmVoterOperation *voter_operation_=nullptr;
    NativeProvider *providers_=nullptr;
    bool context() const;
    bool pathLocked(const NativePath &) const;
    bool queueBcmLocked(NativeBcm &);
};
class NativeNode final {
public:
    NativeNode(NativeDomain &,const ActualNodeFields &);
    NativeNode(const NativeNode &)=delete;
    NativeNode &operator=(const NativeNode &)=delete;
private:
    friend class NativeDomain;friend class BandwidthChange;friend class BcmAggregation;
    friend class NativeConstraintApplication;
    NativeDomain &domain_;const ActualNodeFields fields_;
    bool linked_=false;NativeNode *domain_next_=nullptr;
    NativeRequest *requests_=nullptr;size_t request_count_=0;
    uint32_t avg_=0,peak_=0;
    uint64_t sum_avg_[SourceBucketCount]{},max_peak_[SourceBucketCount]{};
    bool perf_mode_[SourceBucketCount]{};
};
class NativeRequest final {
public:
    explicit NativeRequest(NativeNode &);
    NativeRequest(const NativeRequest &)=delete;
    NativeRequest &operator=(const NativeRequest &)=delete;
private:
    friend class NativeDomain;friend class NativePath;friend class BandwidthChange;
    friend class NativeConstraintApplication;
    NativeNode &node_;NativePath *path_=nullptr;NativeRequest *node_next_=nullptr;
    // Exact path_init kzalloc + enabled=true CPU request initialization.
    uint32_t tag_=0,avg_=0,peak_=0;bool enabled_=true;
};
class NativePath final {
public:
    NativePath(NativeDomain &,NativeRequest *const *actual_requests,size_t actual_count,size_t capacity);
    TagResult storeActualTag(uint32_t);
    NativePath(const NativePath &)=delete;
    NativePath &operator=(const NativePath &)=delete;
private:
    friend class NativeDomain;friend class BandwidthChange;friend class BcmAggregation;
    friend class NativeConstraintApplication;
    NativeDomain &domain_;NativeRequest *const *const requests_;
    const size_t count_,capacity_;bool attached_=false;
};
class NativeVoter final {
public:
    NativeVoter(NativeDomain &,IORecursiveLock *actual_voter_gate,const volatile bool *actual_init);
    NativeVoter(const NativeVoter &)=delete;
    NativeVoter &operator=(const NativeVoter &)=delete;
private:
    friend class NativeDomain;friend class BandwidthChange;friend class BcmAggregation;
    friend class NativeBcmRpmhCommit;friend class NativeBcmVoterOperation;
    friend class NativeConstraintApplication;
    NativeDomain &domain_;IORecursiveLock *const gate_;const volatile bool *const init_;
    bool linked_=false;NativeVoter *domain_next_=nullptr;
    NativeBcm *commit_head_=nullptr,*commit_tail_=nullptr,*ws_head_=nullptr,*ws_tail_=nullptr;
    BcmAggregation *pending_=nullptr;
};
class NativeBcm final {
public:
    NativeBcm(NativeVoter &,const ActualBcmFields &);
    NativeBcm(const NativeBcm &)=delete;
    NativeBcm &operator=(const NativeBcm &)=delete;
private:
    friend class NativeDomain;friend class BcmAggregation;
    friend class NativeBcmRpmhCommit;friend class NativeBcmVoterOperation;
    NativeVoter &voter_;const ActualBcmFields fields_;
    bool commit_linked_=false,ws_linked_=false;
    NativeBcm *commit_prev_=nullptr,*commit_next_=nullptr,*ws_prev_=nullptr,*ws_next_=nullptr;
    uint64_t vote_x_[SourceBucketCount]{},vote_y_[SourceBucketCount]{};
};
class BandwidthChange final {
public:
    BandwidthChange(NativePath &,uint32_t actual_avg_kbps,uint32_t actual_peak_kbps);
    AggregateResult stageActualRequests();
    BandwidthChange(const BandwidthChange &)=delete;
    BandwidthChange &operator=(const BandwidthChange &)=delete;
private:
    friend class BcmAggregation;
    friend class NativeConstraintApplication;
    NativePath &path_;const uint32_t avg_,peak_;bool attempted_=false;
    AggregateResult result_{};
    bool aggregateNodeLocked(NativeNode &);
};
class BcmAggregation final {
public:
    BcmAggregation(BandwidthChange &,NativeVoter &);
    AggregateResult aggregateActualVotes();
    BcmAggregation(const BcmAggregation &)=delete;
    BcmAggregation &operator=(const BcmAggregation &)=delete;
private:
    friend class NativeBcmRpmhCommit;friend class NativeBcmVoterOperation;
    explicit BcmAggregation(NativeBcmVoterOperation &);
    bool predecessorLocked() const;
    BandwidthChange *change_=nullptr;NativeBcmVoterOperation *operation_=nullptr;NativeVoter &voter_;bool attempted_=false;
    AggregateResult result_{};
    bool aggregateMaskLocked(NativeBcm &,uint32_t);
    bool aggregateNumericLocked(NativeBcm &);
    bool bcmNodesLocked(const NativeBcm &) const;
};
}
#endif
