// SPDX-License-Identifier: BSD-2-Clause-Patent
extern "C" {
int zorn26_direct_read_gmu_word(void *hfi, uint32_t word, uint32_t *out);
int zorn26_direct_write_gmu_word(void *hfi, uint32_t word, uint32_t value);
int zorn26_direct_query_ab(void *hfi, uint32_t *supportedOut);
int zorn26_direct_dcvs_vote(void *hfi, uint32_t gpuVote, uint32_t encodedBw, uint32_t diag[4]);
}

class ZornGen7DarwinBoardOwner {
public:
    static ZornGen7HostRing26 *liveRing()
    {
        auto *lock = __atomic_load_n(&presentationRegistry, __ATOMIC_ACQUIRE);
        if (!lock) return nullptr;
        IOLockLock(lock);
        auto *ring = presentationOwner;
        IOLockUnlock(lock);
        return ring;
    }

    static bool tryLockRing(ZornGen7HostRing26::Storage &s)
    {
        if (!normal() || !s.appSerial || !s.issuer ||
            IORecursiveLockHaveLock(&s.gate) || s.issuerHeld() || s.appSerialHeld())
            return false;
        if (!IOLockTryLock(s.appSerial)) return false;
        __atomic_store_n(&s.appSerialThread, current_thread(), __ATOMIC_RELEASE);
        s.lockIssuer();
        return true;
    }

    static void unlockRing(ZornGen7HostRing26::Storage &s)
    {
        s.unlockIssuer();
        __atomic_store_n(&s.appSerialThread, THREAD_NULL, __ATOMIC_RELEASE);
        IOLockUnlock(s.appSerial);
    }

    static int checkHealthyLocked(ZornGen7HostRing26 &ring, ZornGen7HostRing26::Storage &s, void *hfi)
    {
        if (s.hfi || &s.hfiOwner != hfi) return -3;
        if (__atomic_load_n(&s.stopped, __ATOMIC_ACQUIRE) ||
            s.irq.halted() || s.gmu.halted() || s.hfiHalted() || s.domain.faulted() ||
            s.native.poisoned() || s.runtimeVm.poisoned() || s.runtimeSubmit.poisoned() ||
            !ring.bootstrapHealthy())
            return -3;
        if (!__atomic_load_n(&s.runtimeReady, __ATOMIC_ACQUIRE) ||
            __atomic_load_n(&s.presentationRuntimeState, __ATOMIC_ACQUIRE) != 2u ||
            s.appOobTransition || s.appOperationPending || s.appExecutionPending ||
            s.kernelIoActive || s.kernelTaskActive)
            return 1;
        return 0;
    }

    static int ringReady(void *hfi)
    {
        auto *ring = liveRing();
        if (!ring || !ring->storage_) return 0;
        const auto &s = *ring->storage_;
        if (s.hfi || &s.hfiOwner != hfi) return 0;
        if (__atomic_load_n(&s.stopped, __ATOMIC_ACQUIRE) ||
            !__atomic_load_n(&s.runtimeReady, __ATOMIC_ACQUIRE) ||
            __atomic_load_n(&s.presentationRuntimeState, __ATOMIC_ACQUIRE) != 2u)
            return 0;
        return 1;
    }

    static bool readXo64(void *hfi, uint64_t &out)
    {
        uint32_t hi1 = 0, lo = 0, hi2 = 0;
        if (zorn26_direct_read_gmu_word(hfi, 0x1f845u, &hi1) ||
            zorn26_direct_read_gmu_word(hfi, 0x1f844u, &lo) ||
            zorn26_direct_read_gmu_word(hfi, 0x1f845u, &hi2))
            return false;
        if (hi2 != hi1 && zorn26_direct_read_gmu_word(hfi, 0x1f844u, &lo))
            return false;
        out = (uint64_t(hi2) << 32) | lo;
        return true;
    }

    static int queryAb(void *hfi, uint32_t *supportedOut)
    {
        auto *ring = liveRing();
        if (!ring || !ring->storage_) return 1;
        auto &s = *ring->storage_;
        if (!tryLockRing(s)) return 1;
        int rc = checkHealthyLocked(*ring, s, hfi);
        if (rc == 0) rc = zorn26_direct_query_ab(hfi, supportedOut);
        unlockRing(s);
        return rc;
    }

    static int initXo(void *hfi, uint64_t *busyOut, uint32_t *xoModeOut)
    {
        if (busyOut) *busyOut = 0;
        if (xoModeOut) *xoModeOut = 0;
        auto *ring = liveRing();
        if (!ring || !ring->storage_) return 1;
        auto &s = *ring->storage_;
        if (!tryLockRing(s)) return 1;
        int rc = checkHealthyLocked(*ring, s, hfi);
        if (rc == 0) {
            uint32_t xoEn = 0, xoSel = 0;
            uint64_t busy = 0;
            if (!zorn26_direct_read_gmu_word(hfi, 0x1f840u, &xoEn) &&
                !zorn26_direct_read_gmu_word(hfi, 0x1f841u, &xoSel)) {
                if (xoEn == 1u && (xoSel & 0xffu) == 32u && readXo64(hfi, busy)) {
                    if (busyOut) *busyOut = busy;
                    if (xoModeOut) *xoModeOut = 1u;
                } else {
                    const uint32_t nextSel = (xoSel & ~0xffu) | 32u;
                    (void)zorn26_direct_write_gmu_word(hfi, 0x1f841u, nextSel);
                    (void)zorn26_direct_write_gmu_word(hfi, 0x1f840u, 1u);
                    if (!zorn26_direct_read_gmu_word(hfi, 0x1f840u, &xoEn) &&
                        !zorn26_direct_read_gmu_word(hfi, 0x1f841u, &xoSel) &&
                        xoEn == 1u && (xoSel & 0xffu) == 32u && readXo64(hfi, busy)) {
                        if (busyOut) *busyOut = busy;
                        if (xoModeOut) *xoModeOut = 2u;
                    }
                }
            }
        }
        unlockRing(s);
        return rc;
    }

    static int sample(void *hfi, uint64_t *busyOut, uint32_t *xoValidOut,
        uint32_t *outstandingOut, uint32_t *appOobOut)
    {
        if (busyOut) *busyOut = 0;
        if (xoValidOut) *xoValidOut = 0;
        if (outstandingOut) *outstandingOut = 0;
        if (appOobOut) *appOobOut = 0;
        auto *ring = liveRing();
        if (!ring || !ring->storage_) return 1;
        auto &s = *ring->storage_;
        if (!tryLockRing(s)) return 1;
        int rc = checkHealthyLocked(*ring, s, hfi);
        if (rc == 0) {
            uint64_t busy = 0;
            if (readXo64(hfi, busy)) {
                if (busyOut) *busyOut = busy;
                if (xoValidOut) *xoValidOut = 1u;
            }
            const uint32_t subTail = s.native.lastSubmitted();
            const uint32_t subDone = s.native.completedFence();
            const uint32_t hwQueued = (subTail > subDone) ? (subTail - subDone) : 0u;
            const uint32_t rtQueued = static_cast<uint32_t>(s.runtimeSubmit.outstanding());
            const uint32_t queued = hwQueued > rtQueued ? hwQueued : rtQueued;
            if (outstandingOut) *outstandingOut = queued;
            if (appOobOut) *appOobOut = s.appOobActive ? 1u : 0u;
        }
        unlockRing(s);
        return rc;
    }

    static int voteDcvs(void *hfi, uint32_t gpuVote, uint32_t encodedBw, uint32_t diag[4])
    {
        auto *ring = liveRing();
        if (!ring || !ring->storage_) return 1;
        auto &s = *ring->storage_;
        if (!tryLockRing(s)) return 1;
        int rc = checkHealthyLocked(*ring, s, hfi);
        if (rc == 0) rc = zorn26_direct_dcvs_vote(hfi, gpuVote, encodedBw, diag);
        unlockRing(s);
        return rc;
    }

    static void diagSnapshot(uint32_t out[12])
    {
        for (unsigned i = 0; i < 12; ++i) out[i] = 0;
        out[11] = __atomic_load_n(&gZornRingStopLine, __ATOMIC_RELAXED);
        auto *ring = liveRing();
        if (!ring || !ring->storage_) return;
        const auto &s = *ring->storage_;
        out[0] = 1u;
        uint32_t flags = 0;
        if (__atomic_load_n(&s.stopped, __ATOMIC_ACQUIRE)) flags |= 1u << 0;
        if (s.irq.halted()) flags |= 1u << 1;
        if (s.gmu.halted()) flags |= 1u << 2;
        if (s.hfiHalted()) flags |= 1u << 3;
        if (s.domain.faulted()) flags |= 1u << 4;
        if (s.native.poisoned()) flags |= 1u << 5;
        if (s.runtimeVm.poisoned()) flags |= 1u << 6;
        if (s.runtimeSubmit.poisoned()) flags |= 1u << 7;
        if (s.appOobActive) flags |= 1u << 8;
        if (s.appOobTransition) flags |= 1u << 9;
        if (s.appOperationPending) flags |= 1u << 10;
        if (s.presentProgress.failed) flags |= 1u << 11;
        flags |= (__atomic_load_n(&s.presentationRuntimeState, __ATOMIC_ACQUIRE) & 0xfu) << 12;
        out[1] = flags;
        out[2] = s.ring.hwfault;
        out[3] = s.ring.status;
        out[4] = s.ring.irq;
        out[5] = s.native.lastSubmitted();
        out[6] = s.native.completedFence();
        out[7] = s.ring.rptr;
        out[8] = s.ring.wptr;
        out[9] = static_cast<uint32_t>(s.ioRaw);
        out[10] = s.ioAddress;
    }
};

extern "C" int zorn26_host_ring_ready(void *hfi)
{
    return ZornGen7DarwinBoardOwner::ringReady(hfi);
}

extern "C" int zorn26_host_ring_query_ab(void *hfi, uint32_t *supportedOut)
{
    return ZornGen7DarwinBoardOwner::queryAb(hfi, supportedOut);
}

extern "C" int zorn26_host_ring_init_xo(void *hfi, uint64_t *busyOut, uint32_t *xoModeOut)
{
    return ZornGen7DarwinBoardOwner::initXo(hfi, busyOut, xoModeOut);
}

extern "C" int zorn26_host_ring_sample(void *hfi, uint64_t *busyOut, uint32_t *xoValidOut,
    uint32_t *outstandingOut, uint32_t *appOobOut)
{
    return ZornGen7DarwinBoardOwner::sample(hfi, busyOut, xoValidOut, outstandingOut, appOobOut);
}

extern "C" int zorn26_host_ring_dcvs_vote(void *hfi, uint32_t gpuVote, uint32_t encodedBw, uint32_t diag[4])
{
    return ZornGen7DarwinBoardOwner::voteDcvs(hfi, gpuVote, encodedBw, diag);
}

extern "C" void zorn26_host_ring_diag_snapshot(uint32_t out[12])
{
    ZornGen7DarwinBoardOwner::diagSnapshot(out);
}
