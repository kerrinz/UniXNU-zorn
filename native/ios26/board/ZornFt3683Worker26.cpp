// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornFt3683Worker26.h"
#include "ZornTouchThread26.h"
#include "ZornTouchPacing.h"

OSDefineMetaClassAndStructors(ZornFt3683Worker26, OSObject);
extern "C" {
extern volatile uint32_t zorn_touch_active_contacts;
void zorn26_touch_arm_irq(uintptr_t irqPinVa);
void zorn26_touch_disarm_irq(void);
uint32_t zorn26_touch_irq_seq(void);
void zorn26_touch_wait_frame(uint32_t seqBeforeRead, unsigned active, unsigned fallbackPollMs);
}
static inline uint64_t zornTouchNowMs() {
    uint64_t cnt = 0, hz = 0;
    __asm__ volatile("mrs %0, cntfrq_el0\n\tisb\n\tmrs %1, cntpct_el0" : "=r"(hz), "=r"(cnt));
    return hz ? ((cnt * 1000ULL) / hz) : 0ULL;
}

IOReturn ZornFt3683Worker26::create(OSObject &actualBusStorage,
    ZornTouchIdBus &actualBus, ZornTouchEventService26 &actualInitializedService,
    ZornFt3683Worker26 *&output)
{
    output = new ZornFt3683Worker26;
    if (!output) return kIOReturnNoMemory;
    if (!output->init()) { output->release(); output = nullptr; return kIOReturnError; }
    output->lock_ = IOLockAlloc();
    if (!output->lock_) return kIOReturnNoMemory; // caller retains partial object
    actualBusStorage.retain();
    actualInitializedService.retain();
    output->busStorage_ = &actualBusStorage;
    output->bus_ = &actualBus;
    output->service_ = &actualInitializedService;
    return kIOReturnSuccess;
}

IOReturn ZornFt3683Worker26::start(unsigned pacingMode, uint32_t frameReadLimit)
{return startMode(pacingMode,{false,frameReadLimit});}
IOReturn ZornFt3683Worker26::startContinuous(unsigned pacingMode)
{return startMode(pacingMode,{true,0});}
IOReturn ZornFt3683Worker26::startMode(unsigned pacingMode,ZornTouchRunPolicy26 policy)
{
    ZornTouchPacing::Settings pacing;
    if (!lock_ || !bus_ || !service_) return kIOReturnNotReady;
    if (!policy.valid() || !ZornTouchPacing::select(pacingMode, pacing))
        return kIOReturnBadArgument;
    IOLockLock(lock_);
    if (status_.startAttempted || status_.stopRequested || !serviceReady_ ||
        !service_->acceptingFrames() ||
        status_.phase != Phase::BaselineReady) {
        IOLockUnlock(lock_);
        return kIOReturnNotPermitted;
    }
    status_.startAttempted = true;
    pollMs_ = pacing.pollMs;
    runPolicy_ = policy;status_.continuous=policy.continuous;
    bus_->cooperateEvery = pacingMode ? 768u : pacing.cooperateBytes;
    // The continuation owns this reference. The host separately retains the
    // worker and its bus and HID resources across success and failure.
    retain();
    // Genuine Mach-private C header scope, kept outside IOKit C++ headers.
    // The adapter returns the actual priority81 creation result unchanged.
    const kern_return_t rc = ZornTouchStartThread26(continuation, this);
    status_.threadCreateStatus = rc;
    status_.threadCreateReturned = true;
    if (rc == KERN_SUCCESS) {
        status_.phase = Phase::Queued;
    }
    IOLockUnlock(lock_);
    // XNU returns a creation error before thread_start, so there is no
    // continuation to drop the reference in this case.
    if (rc != KERN_SUCCESS) release();
    return kIOReturnSuccess; // accepted attempt; never a fabricated thread ACK
}

void ZornFt3683Worker26::requestStop()
{
    if (!lock_) return;
    IOLockLock(lock_);
    status_.stopRequested = true;
    IOLockUnlock(lock_);
}

ZornFt3683Worker26::Status ZornFt3683Worker26::readStatus()
{
    if (!lock_) return status_;
    IOLockLock(lock_);
    const Status result = status_;
    IOLockUnlock(lock_);
    return result;
}

bool ZornFt3683Worker26::stopRequested()
{
    IOLockLock(lock_);
    const bool stop = status_.stopRequested;
    IOLockUnlock(lock_);
    return stop;
}

void ZornFt3683Worker26::publishSource(const ZornFt3683Source26::Result &result)
{
    IOLockLock(lock_);
    status_.lastSource = result;
    status_.lastSourceValid = true;
    IOLockUnlock(lock_);
}

void ZornFt3683Worker26::releaseContacts()
{
    const IOReturn rc = source_.releaseAndReset(*service_);
    IOLockLock(lock_);
    status_.contactReleaseStatus = rc;
    status_.contactReleaseReturned = true;
    IOLockUnlock(lock_);
}

void ZornFt3683Worker26::finish(End reason)
{
    IOLockLock(lock_);
    status_.end = reason;
    status_.phase = Phase::Finished;
    status_.producerFinished = true;
    IOLockUnlock(lock_);
    // The host continues to hold the real resources after polling stops.
}

void ZornFt3683Worker26::calibrateBeforeServiceStart()
{
    using Outcome = ZornFt3683Source26::Outcome;
    IOLockLock(lock_);
    if (status_.baselineAttempted || status_.startAttempted) {
        IOLockUnlock(lock_); return;
    }
    status_.baselineAttempted = true;
    status_.phase = Phase::Calibrating;
    IOLockUnlock(lock_);
    unsigned accepted = 0;
    for (unsigned attempt = 0; attempt < 12 && accepted < 8; ++attempt) {
        if (stopRequested()) { finish(End::Requested); return; }
        const auto result = source_.collectBaseline(*bus_);
        publishSource(result);
        IOLockLock(lock_);
        ++status_.baselineAttempts;
        if (result.outcome == Outcome::BaselineAccepted) ++accepted;
        status_.acceptedBaselines = accepted;
        IOLockUnlock(lock_);
        if (result.outcome == Outcome::BusNotPrepared) {
            finish(End::BusUnavailable); return;
        }
        IOSleep(50); // original twelve-attempt/eight-baseline cadence
    }
    if (stopRequested()) { finish(End::Requested); return; }
    if (accepted < 4) { finish(End::BaselineInsufficient); return; }
    IOLockLock(lock_);
    status_.phase = Phase::BaselineReady;
    IOLockUnlock(lock_);
}

void ZornFt3683Worker26::markServiceStarted()
{
    IOLockLock(lock_);
    serviceReady_ = true;
    IOLockUnlock(lock_);
}

void ZornFt3683Worker26::run()
{
    using Outcome = ZornFt3683Source26::Outcome;
    IOLockLock(lock_);
    status_.workerEntered = true;
    status_.phase = Phase::Polling;
    IOLockUnlock(lock_);
    End reason = End::FrameLimit;
    unsigned bad = 0;
    bool releasedDuringFailure = false;
    // The explicit continuous mode has no decrementing/wrapping read index.
    // Existing cooperative stop and actual bad-frame limits remain mandatory.
    uint64_t activeUntilMs = 0;
    zorn26_touch_arm_irq(bus_ ? bus_->pins[5] : 0u);
    ZornTouchReadBudget26 budget(runPolicy_);
    while (budget.next()) {
        const uint32_t irqSeq = zorn26_touch_irq_seq();
        if (stopRequested()) { reason = End::Requested; break; }
        if (!service_->acceptingFrames()) { reason = End::ServiceStopped; break; }
        const auto result = source_.readAndSubmit(*bus_, *service_);
        publishSource(result);
        IOLockLock(lock_);
        ++status_.framesRead;
        IOLockUnlock(lock_);
        if (!service_->acceptingFrames()) { reason = End::ServiceStopped; break; }
        const bool dispatched = result.outcome == Outcome::DispatchReturned;
        if (dispatched && result.detail.dispatchStatus == kIOReturnSuccess) {
            bad = 0;
            releasedDuringFailure = false;
        } else if (dispatched || result.outcome == Outcome::TransportError ||
                   result.outcome == Outcome::DecodeRejected) {
            ++bad;
            // Keep the existing three/ten frame bounds for a broken input
            // stream, including actual failures before a frame is accepted.
            // One cleanup here is sufficient if the release was accepted.
            if (bad == 3) {
                releaseContacts();
                releasedDuringFailure = readStatus().contactReleaseStatus == kIOReturnSuccess;
            }
        } else {
            reason = result.outcome == Outcome::BusNotPrepared
                ? End::BusUnavailable : End::SourceContract;
            break;
        }
        IOLockLock(lock_);
        status_.consecutiveBad = bad;
        IOLockUnlock(lock_);
        if (bad >= 10) { reason = End::ConsecutiveBadLimit; break; }
        const uint64_t nowMs = zornTouchNowMs();
        if (__atomic_load_n(&zorn_touch_active_contacts, __ATOMIC_RELAXED) > 0u)
            activeUntilMs = nowMs + 600ULL;
        zorn26_touch_wait_frame(irqSeq, (nowMs < activeUntilMs) ? 1u : 0u, pollMs_);
    }
    zorn26_touch_disarm_irq();
    // A stopped service has already closed dispatch. Preserve any genuine
    // earlier release result and finish without another HID call.
    if (service_->acceptingFrames()) {
        if (!releasedDuringFailure) releaseContacts();
    } else if (reason == End::FrameLimit) {
        reason = End::ServiceStopped;
    }
    finish(reason);
}

void ZornFt3683Worker26::continuation(void *parameter, wait_result_t)
{
    auto *worker = static_cast<ZornFt3683Worker26 *>(parameter);
    worker->run();
    worker->release();
    ZornTouchExitThread26();
}

void ZornFt3683Worker26::free()
{
    // The host's retained worker keeps these borrows alive independently of
    // the thread reference, including after a failed start or completed run.
    OSSafeReleaseNULL(service_);
    OSSafeReleaseNULL(busStorage_);
    if (lock_) { IOLockFree(lock_); lock_ = nullptr; }
    OSObject::free();
}
