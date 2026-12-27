/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_SMMU_STAGE1_TLB_H
#define ZORN_GEN7_SMMU_STAGE1_TLB_H
#include "ZornGen7SmmuControllerPower.h"

namespace ZornGen7Smmu {
enum class Stage1FlushSource : uint32_t { Unknown, Qsmmuv500Adreno };
enum class TlbSyncDebug : uint32_t { Unknown, Disabled, Enabled };
struct ControllerTlbState {
    ControllerPower &power;
    TlbSyncDebug source_debug;
    volatile uint64_t *sync_timed_out;
};

struct DeferredTableRetirement;
struct Stage1TlbFields {
    Stage1FlushSource source;
    ArmSmmu4KMmio *context_page;
    const volatile uint16_t *asid;
    IOSimpleLock *gather_lock;
    IOSimpleLock *sync_lock;
    volatile bool *skip;
    volatile bool *deferred_flush;
    DeferredTableRetirement *const *retirements;
    // Owned IRQ-safe callbacks only. Ordinary sleeping MMIO callbacks are
    // incompatible with gather/sync spinlocks and must never be supplied.
    const ArmSmmu4KIo *guarded_context_io=nullptr;
};

enum class FlushAdmission : uint32_t { InputUnavailable, SkipWithoutRuntimeGet, NeedsRuntimeGet };
enum class FlushAssessment : uint32_t {
    InputUnavailable, SkippedAfterRuntimeGet, NeedsActualRetirement,
    IoFailed, PriorSyncTimeout, SyncTimedOut, Synchronized
};
struct FlushResult {
    FlushAssessment assessment;
    bool raw_status_available;
    int32_t raw_status;
    bool timeout_handler_required;
};

/* This domain borrows a registered S1 bank, ASID, original gather/sync
 * locks and actual retirement-head cell. Domains on one controller share
 * the actual controller timeout word. The owner holds the startup gate,
 * establishes context preaccess and holds runtime PM across the powered
 * operation. The power reference must belong to that same controller.
 *
 * A nonempty retirement list requires its actual page-retirement owner.
 * A sync timeout leaves the existing deferred state and returns the exact
 * inner result and timeout-handler boundary to the retaining caller.
 */
class Stage1TlbDomain final {
public:
    Stage1TlbDomain(const ControllerTlbState &, const Stage1TlbFields &);
    Stage1TlbDomain(const Stage1TlbDomain &) = delete;
    Stage1TlbDomain &operator=(const Stage1TlbDomain &) = delete;

    bool setSkipActual(bool);
    FlushAdmission prepareActualFlush();
    FlushResult forceFlushWithControllerReference(const ControllerPower::Reference &);
private:
    friend class ZornGen7CxGdsc::Startup;
    const ControllerTlbState &controller_;
    const Stage1TlbFields fields_;
    bool gatherContext() const;
    FlushResult flushLocked();
    FlushResult synchronizeLocked(const ArmSmmu4KIo &);
};
}
#endif
