// SPDX-License-Identifier: BSD-2-Clause-Patent
// Called under the submit issuer. No new direct flip can start until
// this submission commits. Never wait for fLock while holding the issuer.
uint32_t ZornScanLease26::waitingWriters{};
uint32_t ZornScanLease26::shown{};
uint32_t ZornScanLease26::pending{};
uint32_t ZornScanLease26::queued{};
extern "C" volatile uint32_t zorn_swapwait_stats[6];
extern "C" volatile uint32_t zorn_swap_diag[6];
static inline void zorn26_refresh_swap_diag(IOMobileFramebuffer *fb)
{
    if (!fb) return;
    __atomic_store_n(&zorn_swap_diag[0], __atomic_load_n(&fb->fZornEndedSwapID, __ATOMIC_RELAXED), __ATOMIC_RELAXED);
    __atomic_store_n(&zorn_swap_diag[1], __atomic_load_n(&fb->fZornPendingSwapID, __ATOMIC_RELAXED), __ATOMIC_RELAXED);
    __atomic_store_n(&zorn_swap_diag[2], __atomic_load_n(&fb->fZornPresentedSwapID, __ATOMIC_RELAXED), __ATOMIC_RELAXED);
    __atomic_store_n(&zorn_swap_diag[3], __atomic_load_n(&fb->fZornRetiredSwapID, __ATOMIC_RELAXED), __ATOMIC_RELAXED);
    __atomic_store_n(&zorn_swap_diag[4], __atomic_load_n(&fb->fSwapsWaiting, __ATOMIC_RELAXED), __ATOMIC_RELAXED);
    __atomic_store_n(&zorn_swap_diag[5], __atomic_load_n(&fb->fZornPresenterStopped, __ATOMIC_RELAXED) ? 1u : 0u, __ATOMIC_RELAXED);
}
extern "C" bool zorn26_reclaim_scan_for(uint32_t target)
{
    auto *fb = gFramebuffer;
    if (!fb || !fb->fLock) return false;
    bool locked = false;
    for (unsigned tries = 0; tries < 40; ++tries) {
        if (IOLockTryLock(fb->fLock)) { locked = true; break; }
        if (tries < 20) {
            IODelay(15);
        } else {
            ZornDpuSmmu26::sleepExactUs((event_t)fb->fLock, 150u);
        }
    }
    if (!locked) return false;
    bool ok = false;
    if (!ZornDpuSmmu26::uncertain() && ZornDpuSmmu26::settlePending()) {
        const uint32_t curShown = __atomic_load_n(&ZornScanLease26::shown, __ATOMIC_ACQUIRE);
        const uint32_t curPending = __atomic_load_n(&ZornScanLease26::pending, __ATOMIC_ACQUIRE);
        if (target != 0 && target != curShown && curPending == 0) {
            ok = true;
        } else {
            ok = ZornDpuSmmu26::gState.shownSlot < 0 ||
                (zorn26_native_writer_ready527(fb) && ZornDpuSmmu26::seedBack(fb) &&
                 ZornDpuSmmu26::revertToBack());
            if (ok && ZornDpuSmmu26::gState.shownSlot < 0) {
                const uint32_t pres = __atomic_load_n(&fb->fZornPresentedSwapID, __ATOMIC_ACQUIRE);
                if (pres != 0 && int32_t(pres - __atomic_load_n(&fb->fZornRetiredSwapID, __ATOMIC_ACQUIRE)) > 0)
                    __atomic_store_n(&fb->fZornRetiredSwapID, pres, __ATOMIC_RELEASE);
                thread_wakeup((event_t)&fb->fZornPresentedSwapID);
            }
        }
    }
    if (ZornDpuSmmu26::uncertain())
        __atomic_store_n(&zornGopTransferUncertain339, 1u, __ATOMIC_RELEASE);
    IOLockUnlock(fb->fLock);
    return ok;
}
extern "C" bool zorn26_reclaim_scan()
{
    return zorn26_reclaim_scan_for(0);
}

extern "C" bool zorn26_swap_in_flight(void)
{
    auto *fb = gFramebuffer;
    if (!fb) return false;
    return __atomic_load_n(&fb->fZornSwapDone, __ATOMIC_ACQUIRE) <
           __atomic_load_n(&fb->fZornSwapSeq, __ATOMIC_ACQUIRE) &&
           !__atomic_load_n(&fb->fZornPresenterStopped, __ATOMIC_ACQUIRE);
}

extern "C" void zorn26_wait_scan_ready(void)
{
    auto *fb = gFramebuffer;
    if (!fb) return;
    if (fb->fSwapLock && zorn26_swap_in_flight()) {
        IOLockLock(fb->fSwapLock);
        const uint64_t targetSeq = __atomic_load_n(&fb->fZornSwapSeq, __ATOMIC_ACQUIRE);
        AbsoluteTime deadline;
        clock_interval_to_deadline(25, kMillisecondScale, &deadline);
        while (__atomic_load_n(&fb->fZornSwapDone, __ATOMIC_ACQUIRE) < targetSeq &&
               !__atomic_load_n(&fb->fZornPresenterStopped, __ATOMIC_ACQUIRE)) {
            if (IOLockSleepDeadline(fb->fSwapLock, &fb->fZornSwapDone, deadline, THREAD_UNINT) == THREAD_TIMED_OUT)
                break;
        }
        IOLockUnlock(fb->fSwapLock);
    }
    if (fb->fLock && ZornDpuSmmu26::isActive() && !ZornDpuSmmu26::uncertain() &&
        __atomic_load_n(&ZornScanLease26::pending, __ATOMIC_ACQUIRE) != 0) {
        uint64_t startNs = 0, nowNs = 0;
        absolutetime_to_nanoseconds(mach_absolute_time(), &startNs);
        bool settled = false;
        for (unsigned iter = 0; iter < 300; ++iter) {
            if (__atomic_load_n(&ZornScanLease26::pending, __ATOMIC_ACQUIRE) == 0 ||
                !ZornDpuSmmu26::isActive() || ZornDpuSmmu26::uncertain()) {
                settled = true;
                break;
            }
            if (IOLockTryLock(fb->fLock)) {
                const bool stillPending = ZornDpuSmmu26::trySettlePending(iter > 0);
                if (ZornDpuSmmu26::uncertain())
                    __atomic_store_n(&zornGopTransferUncertain339, 1u, __ATOMIC_RELEASE);
                IOLockUnlock(fb->fLock);
                if (!stillPending) {
                    if (__atomic_load_n(&ZornScanLease26::pending, __ATOMIC_ACQUIRE) == 0)
                        settled = true;
                    break;
                }
            }
            absolutetime_to_nanoseconds(mach_absolute_time(), &nowNs);
            if (nowNs - startNs >= 40000000ULL) break;
            ZornDpuSmmu26::sleepExactUs((event_t)&ZornDpuSmmu26::gState, 150u);
        }
        if (!settled && ZornDpuSmmu26::isActive() && !ZornDpuSmmu26::uncertain() &&
            __atomic_load_n(&ZornScanLease26::pending, __ATOMIC_ACQUIRE) != 0) {
            IOLockLock(fb->fLock);
            (void)ZornDpuSmmu26::settlePending();
            if (ZornDpuSmmu26::uncertain())
                __atomic_store_n(&zornGopTransferUncertain339, 1u, __ATOMIC_RELEASE);
            IOLockUnlock(fb->fLock);
        }
    }
}

static thread_call_t zorn26DpuSettleCall = nullptr;
static uint32_t zorn26DpuSettlePolls = 0;

static void zorn26_schedule_dpu_settle_delay(uint64_t delayNs)
{
    if (!zorn26DpuSettleCall) return;
    uint64_t delta = 0;
    nanoseconds_to_absolutetime(delayNs, &delta);
    thread_call_enter_delayed_with_leeway(
        zorn26DpuSettleCall, nullptr, mach_absolute_time() + delta,
        TIMEOUT_NO_LEEWAY, THREAD_CALL_DELAY_SYS_CRITICAL);
}

static void zorn26_dpu_settle_cb(void *, void *)
{
    auto *fb = gFramebuffer;
    if (!fb || !fb->fLock || !ZornDpuSmmu26::isActive() || ZornDpuSmmu26::uncertain())
        return;
    if (!IOLockTryLock(fb->fLock)) {
        if (__atomic_add_fetch(&zorn26DpuSettlePolls, 1u, __ATOMIC_RELAXED) < 240u)
            zorn26_schedule_dpu_settle_delay(150000ULL);
        return;
    }
    const bool caughtEdge = __atomic_load_n(&zorn26DpuSettlePolls, __ATOMIC_RELAXED) > 0u;
    const bool stillPending = ZornDpuSmmu26::trySettlePending(caughtEdge);
    IOLockUnlock(fb->fLock);
    if (stillPending && __atomic_add_fetch(&zorn26DpuSettlePolls, 1u, __ATOMIC_RELAXED) < 240u)
        zorn26_schedule_dpu_settle_delay(150000ULL);
}

extern "C" void zorn26_arm_dpu_settle(void)
{
    if (!zorn26DpuSettleCall)
        zorn26DpuSettleCall = thread_call_allocate(&zorn26_dpu_settle_cb, nullptr);
    if (!zorn26DpuSettleCall) return;
    __atomic_store_n(&zorn26DpuSettlePolls, 0u, __ATOMIC_RELAXED);
    uint64_t period = 0, step = 0, lead = 0;
    nanoseconds_to_absolutetime(NSEC_PER_SEC / 120ULL, &period);
    nanoseconds_to_absolutetime(150000ULL, &step);
    nanoseconds_to_absolutetime(150000ULL, &lead);
    const uint64_t now = mach_absolute_time();
    const uint64_t te = __atomic_load_n(&zorn_dpu_last_te_abs, __ATOMIC_ACQUIRE);
    uint64_t due = now + step;
    if (te && te <= now && now - te < 4 * period) {
        const uint64_t steps = (now - te) / period + 1;
        const uint64_t nextTe = te + steps * period;
        if (nextTe > now + step + lead && nextTe - now <= period)
            due = nextTe - lead;
    }
    thread_call_enter_delayed_with_leeway(
        zorn26DpuSettleCall, nullptr, due,
        TIMEOUT_NO_LEEWAY, THREAD_CALL_DELAY_SYS_CRITICAL);
}

extern "C" void zorn26_note_swap_pending(uint32_t swapId)
{
    auto *fb = gFramebuffer;
    if (fb && swapId)
        __atomic_store_n(&fb->fZornPendingSwapID, swapId, __ATOMIC_RELEASE);
    zorn26_refresh_swap_diag(fb);
}

extern "C" void zorn26_note_swap_promoted(void)
{
    auto *fb = gFramebuffer;
    if (!fb) return;
    const uint32_t pendingId = __atomic_exchange_n(&fb->fZornPendingSwapID, 0u, __ATOMIC_ACQ_REL);
    if (pendingId == 0u) {
        zorn26_refresh_swap_diag(fb);
        return;
    }
    const uint32_t prev = __atomic_load_n(&fb->fZornPresentedSwapID, __ATOMIC_ACQUIRE);
    if (prev != 0u && int32_t(prev - __atomic_load_n(&fb->fZornRetiredSwapID, __ATOMIC_ACQUIRE)) > 0)
        __atomic_store_n(&fb->fZornRetiredSwapID, prev, __ATOMIC_RELEASE);
    if (int32_t(pendingId - prev) > 0)
        __atomic_store_n(&fb->fZornPresentedSwapID, pendingId, __ATOMIC_RELEASE);
    zorn26_refresh_swap_diag(fb);
    thread_wakeup((event_t)&fb->fZornPresentedSwapID);
}

extern "C" void zorn26_note_swap_copied(uint32_t swapId)
{
    auto *fb = gFramebuffer;
    if (!fb || !swapId) return;
    if (int32_t(swapId - __atomic_load_n(&fb->fZornPresentedSwapID, __ATOMIC_ACQUIRE)) > 0)
        __atomic_store_n(&fb->fZornPresentedSwapID, swapId, __ATOMIC_RELEASE);
    if (int32_t(swapId - __atomic_load_n(&fb->fZornRetiredSwapID, __ATOMIC_ACQUIRE)) > 0)
        __atomic_store_n(&fb->fZornRetiredSwapID, swapId, __ATOMIC_RELEASE);
    zorn26_refresh_swap_diag(fb);
    thread_wakeup((event_t)&fb->fZornPresentedSwapID);
}

extern "C" IOReturn zorn26_swap_wait(IOMobileFramebuffer *fb, uint32_t id, uint64_t flags)
{
    __atomic_fetch_add(&zorn_swapwait_stats[0], 1u, __ATOMIC_RELAXED);
    __atomic_store_n(&zorn_swapwait_stats[5], uint32_t(flags), __ATOMIC_RELAXED);
    zorn26_refresh_swap_diag(fb);
    static uint32_t mode = 1u;
    static bool modeRead = false;
    if (!modeRead) {
        modeRead = true;
        PE_parse_boot_argn("zorn_swapwait", &mode, sizeof(mode));
    }
    if (mode == 0u || !fb || !ZornDpuSmmu26::isActive() ||
        __atomic_load_n(&fb->fZornPresenterStopped, __ATOMIC_ACQUIRE) || id == 0u) {
        __atomic_fetch_add(&zorn_swapwait_stats[1], 1u, __ATOMIC_RELAXED);
        return kIOReturnSuccess;
    }
    const uint32_t ended = __atomic_load_n(&fb->fZornEndedSwapID, __ATOMIC_ACQUIRE);
    if (ended == 0u || int32_t(id - ended) > 0) {
        __atomic_fetch_add(&zorn_swapwait_stats[1], 1u, __ATOMIC_RELAXED);
        return kIOReturnSuccess;
    }
    const bool nonblock = (flags & 0x80000000ULL) != 0;
    const uint32_t waitType = uint32_t(flags & 0x7fffffffULL);
    auto isDone = [&]() -> bool {
        if (!ZornDpuSmmu26::isActive() || __atomic_load_n(&fb->fZornPresenterStopped, __ATOMIC_ACQUIRE))
            return true;
        if (waitType == 1u)
            return int32_t(__atomic_load_n(&fb->fZornPresentedSwapID, __ATOMIC_ACQUIRE) - id) >= 0;
        return int32_t(__atomic_load_n(&fb->fZornRetiredSwapID, __ATOMIC_ACQUIRE) - id) >= 0;
    };
    if (!isDone() && __atomic_load_n(&ZornScanLease26::pending, __ATOMIC_ACQUIRE) != 0 &&
        fb->fLock && IOLockTryLock(fb->fLock)) {
        (void)ZornDpuSmmu26::trySettlePending(false);
        IOLockUnlock(fb->fLock);
    }
    if (isDone()) {
        __atomic_fetch_add(&zorn_swapwait_stats[1], 1u, __ATOMIC_RELAXED);
        return kIOReturnSuccess;
    }
    if (nonblock) {
        __atomic_fetch_add(&zorn_swapwait_stats[2], 1u, __ATOMIC_RELAXED);
        return (mode == 2u) ? kIOReturnBusy : kIOReturnNotReady;
    }
    if (waitType != 1u && int32_t(__atomic_load_n(&fb->fZornEndedSwapID, __ATOMIC_ACQUIRE) - id) <= 0) {
        __atomic_fetch_add(&zorn_swapwait_stats[2], 1u, __ATOMIC_RELAXED);
        return (mode == 2u) ? kIOReturnBusy : kIOReturnNotReady;
    }
    __atomic_fetch_add(&zorn_swapwait_stats[3], 1u, __ATOMIC_RELAXED);
    uint64_t startNs = 0, nowNs = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &startNs);
    for (;;) {
        if (isDone()) {
            __atomic_fetch_add(&zorn_swapwait_stats[1], 1u, __ATOMIC_RELAXED);
            return kIOReturnSuccess;
        }
        if (__atomic_load_n(&ZornScanLease26::pending, __ATOMIC_ACQUIRE) != 0 &&
            fb->fLock && IOLockTryLock(fb->fLock)) {
            (void)ZornDpuSmmu26::trySettlePending(false);
            IOLockUnlock(fb->fLock);
            if (isDone()) {
                __atomic_fetch_add(&zorn_swapwait_stats[1], 1u, __ATOMIC_RELAXED);
                return kIOReturnSuccess;
            }
        }
        absolutetime_to_nanoseconds(mach_absolute_time(), &nowNs);
        if (nowNs - startNs >= 50000000ULL) {
            __atomic_fetch_add(&zorn_swapwait_stats[4], 1u, __ATOMIC_RELAXED);
            return kIOReturnTimeout;
        }
        ZornDpuSmmu26::sleepExactUs((event_t)&fb->fZornPresentedSwapID, 150u);
    }
}
