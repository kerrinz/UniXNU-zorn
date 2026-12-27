// SPDX-License-Identifier: BSD-2-Clause-Patent
// The Gen7 CP writes its 19.2 MHz ALWAYS_ON counter into both timeline stamps.
// gen7_9_0_read_alwayson uses its GMU CX alias for CPU reads over AHB.
static int padReadA750HfiCore(uint32_t reg, uint32_t &value);
static IOLock *padPhaseLock;
#include "PadA750BlockCycles.inc"
static uint64_t padPhaseDeadline;
static struct PadJobStart {
    uint32_t fence;
    uint64_t tick;
} padJobStarts[64]; // Same slot assignment as the ring's CP timestamp page.

static struct PadJobTotals {
    uint64_t observed, rejected, overwritten, before, commands, after;
    uint64_t beforeOverFrame, commandsOverFrame, afterOverFrame, nearStart, nearEnd;
} padJobTotals;

static uint64_t padReadJobClock()
{
    constexpr uint32_t lowReg = 0x1f880, highReg = 0x1f881;
    uint32_t high, low, again;
    if (padReadA750HfiCore(highReg, high) || padReadA750HfiCore(lowReg, low) ||
        padReadA750HfiCore(highReg, again) || high == UINT32_MAX || again == UINT32_MAX)
        return 0;
    if (again != high && (again != high + 1 || padReadA750HfiCore(lowReg, low)))
        return 0;
    return (uint64_t(again) << 32) | low;
}

extern "C" uint64_t opd2404_job_start_tick()
{
    // IORegistry readers request short windows. Idle and unobserved jobs do
    // not access the GPU register for this property.
    if (mach_absolute_time() >= __atomic_load_n(&padPhaseDeadline, __ATOMIC_RELAXED))
        return 0;
    const uint64_t tick = padReadJobClock();
    return tick ? tick : UINT64_MAX;
}

extern "C" void opd2404_job_issued(uint32_t fence, uint64_t tick)
{
    // The submit lock serializes both slot callbacks. Replace the tag on
    // every successful issue, even if sampling stopped or the clock failed.
    auto &slot = padJobStarts[fence & 63];
    if (slot.tick) {
        IOLockLock(padPhaseLock);
        ++padJobTotals.overwritten;
        IOLockUnlock(padPhaseLock);
    }
    slot = {fence, tick};
}

extern "C" void opd2404_job_retired(uint32_t fence, uint32_t stampStatus,
                                    uint64_t start, uint64_t end, uint32_t replays)
{
    auto &slot = padJobStarts[fence & 63];
    if (!slot.tick || slot.fence != fence) {
        padSampleBlockCycles();
        return;
    }
    const uint64_t issued = slot.tick;
    slot.tick = 0;
    const uint64_t retired = padReadJobClock();
    IOLockLock(padPhaseLock);
    if (stampStatus == 31 && !replays && issued <= start && start < end && end <= retired &&
        retired - issued < 60 * UINT64_C(19200000)) {
        constexpr uint64_t frame = 19200000 / 120;
        ++padJobTotals.observed;
        padJobTotals.before += start - issued;
        padJobTotals.commands += end - start;
        padJobTotals.after += retired - end;
        padJobTotals.beforeOverFrame += start - issued > frame;
        padJobTotals.commandsOverFrame += end - start > frame;
        padJobTotals.afterOverFrame += retired - end > frame;
        padJobTotals.nearStart += start - issued < 1920;
        padJobTotals.nearEnd += retired - end < 1920;
    } else {
        ++padJobTotals.rejected;
    }
    IOLockUnlock(padPhaseLock);
    padSampleBlockCycles();
}

static bool padSerializeJobPhases(void *, void *, OSSerialize *serializer)
{
    uint64_t deadline, uptime;
    IOLockLock(padPhaseLock);
    clock_interval_to_deadline(4, kSecondScale, &deadline);
    __atomic_store_n(&padPhaseDeadline, deadline, __ATOMIC_RELAXED);
    absolutetime_to_nanoseconds(mach_absolute_time(), &uptime);
    const auto counts = padJobTotals;
    IOLockUnlock(padPhaseLock);
    const struct { const char *name; uint64_t value; } fields[] = {
        {"UptimeNS", uptime}, {"ObservedJobs", counts.observed}, {"RejectedJobs", counts.rejected},
        {"OverwrittenJobs", counts.overwritten}, {"SubmitToStartTicks", counts.before},
        {"CPSpanTicks", counts.commands}, {"EndToRetireTicks", counts.after},
        {"SubmitToStartOverFrame", counts.beforeOverFrame}, {"CPSpanOverFrame", counts.commandsOverFrame},
        {"EndToRetireOverFrame", counts.afterOverFrame},
        {"SubmitWithin100US", counts.nearStart}, {"RetireWithin100US", counts.nearEnd}
    };
    OSSharedPtr<OSDictionary> sample(OSDictionary::withCapacity(sizeof(fields) / sizeof(fields[0])), OSNoRetain);
    if (!sample) return false;
    for (const auto &field : fields) {
        OSSharedPtr<OSNumber> value(OSNumber::withNumber(field.value, 64), OSNoRetain);
        if (!value || !sample->setObject(field.name, value.get())) return false;
    }
    return sample->serialize(serializer);
}
