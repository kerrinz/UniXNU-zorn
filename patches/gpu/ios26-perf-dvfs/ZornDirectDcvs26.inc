// SPDX-License-Identifier: BSD-2-Clause-Patent
class ZornGen7DarwinBoardOwner {
public:
    static int dcvsReady(ZornGen7DirectHfi26 *hfi)
    {
        if (!hfi || !hfi->healthy() || !hfi->storage_) return 0;
        const auto &s = *hfi->storage_;
        if (!s.prepared || !s.irq || !s.irq->forwardAllowed() ||
            !hfi->bootstrapOobReleaseReturned())
            return 0;
        return 1;
    }

    static int accessGmuWord(ZornGen7DirectHfi26 *hfi, uint32_t word, bool write, uint32_t &value)
    {
        if (!hfi || !hfi->healthy() || !hfi->storage_ || !hfi->storage_->maps) return -1;
        return hfi->storage_->maps->accessGmuHfiWord(word, write, value);
    }

    static int queryAb(ZornGen7DirectHfi26 *hfi, uint32_t *supportedOut)
    {
        if (supportedOut) *supportedOut = 0;
        if (!normal() || !hfi || !hfi->healthy() || !hfi->storage_) return -2;
        auto &s = *hfi->storage_;
        if (s.loop->onThread() || s.loop->inGate() ||
            (s.hostStartup && IORecursiveLockHaveLock(s.hostStartup)))
            return 1;
        if (!IOLockTryLock(s.gate)) return 1;
        const bool busy = !s.prepared || !s.irq || !s.irq->forwardAllowed() ||
            s.commandBusy || s.pending;
        IOLockUnlock(s.gate);
        if (busy) return 1;

        const uint32_t abQuery[2] = {122u, 0u};
        const auto ack = hfi->exchange(12u, abQuery, 2u);
        if (ack.outcome == ZornGen7DirectHfi26::Outcome::Unavailable ||
            ack.outcome == ZornGen7DirectHfi26::Outcome::Busy)
            return 1;
        if (ack.outcome != ZornGen7DirectHfi26::Outcome::ReturnedAck ||
            ack.words < 4u || ack.packet[3] != 0u || ack.packet[2] > 1u)
            return -1;
        if (supportedOut) *supportedOut = ack.packet[2];
        return 0;
    }

    static int voteDcvs(ZornGen7DirectHfi26 *hfi, uint32_t gpuVote, uint32_t encodedBw, uint32_t diag[4])
    {
        if (diag) diag[0] = diag[1] = diag[2] = diag[3] = 0;
        if (!normal() || !hfi || !hfi->healthy() || !hfi->storage_) return -2;
        auto &s = *hfi->storage_;
        if (s.loop->onThread() || s.loop->inGate() ||
            (s.hostStartup && IORecursiveLockHaveLock(s.hostStartup)))
            return 1;
        if (!IOLockTryLock(s.gate)) return 1;
        const bool busy = !s.prepared || !s.irq || !s.irq->forwardAllowed() ||
            s.commandBusy || s.pending;
        IOLockUnlock(s.gate);
        if (busy) return 1;

        const uint32_t payload[3] = {1u, gpuVote, encodedBw};
        const auto ack = hfi->exchange(30u, payload, 3u);
        if (diag) {
            diag[0] = uint32_t(ack.outcome);
            diag[1] = ack.words;
            diag[2] = ack.packet[2];
            diag[3] = ack.packet[3];
        }
        if (ack.outcome == ZornGen7DirectHfi26::Outcome::Unavailable ||
            ack.outcome == ZornGen7DirectHfi26::Outcome::Busy)
            return 1;
        const bool ok = ack.outcome == ZornGen7DirectHfi26::Outcome::ReturnedAck &&
            ack.words >= 3u && ack.packet[2] == 0u && hfi->healthy();
        return ok ? 0 : -1;
    }
};

extern "C" int zorn26_direct_dcvs_ready(void *hfi)
{
    return ZornGen7DarwinBoardOwner::dcvsReady(static_cast<ZornGen7DirectHfi26 *>(hfi));
}

extern "C" int zorn26_direct_read_gmu_word(void *hfi, uint32_t word, uint32_t *out)
{
    if (!out) return -1;
    uint32_t val = 0;
    const int rc = ZornGen7DarwinBoardOwner::accessGmuWord(
        static_cast<ZornGen7DirectHfi26 *>(hfi), word, false, val);
    if (!rc) *out = val;
    return rc;
}

extern "C" int zorn26_direct_write_gmu_word(void *hfi, uint32_t word, uint32_t value)
{
    uint32_t val = value;
    return ZornGen7DarwinBoardOwner::accessGmuWord(
        static_cast<ZornGen7DirectHfi26 *>(hfi), word, true, val);
}

extern "C" int zorn26_direct_query_ab(void *hfi, uint32_t *supportedOut)
{
    return ZornGen7DarwinBoardOwner::queryAb(
        static_cast<ZornGen7DirectHfi26 *>(hfi), supportedOut);
}

extern "C" int zorn26_direct_dcvs_vote(void *hfi, uint32_t gpuVote, uint32_t encodedBw, uint32_t diag[4])
{
    return ZornGen7DarwinBoardOwner::voteDcvs(
        static_cast<ZornGen7DirectHfi26 *>(hfi), gpuVote, encodedBw, diag);
}
