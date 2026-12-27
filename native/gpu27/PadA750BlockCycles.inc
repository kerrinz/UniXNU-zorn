// SPDX-License-Identifier: BSD-2-Clause-Patent
// Gen7.9.1 BR counter slot zero in each block. The selector and counter
// addresses are dword indices from OnePlus gen7_reg.h. We only read a slot
// when it already selects the zero countable in a7xx_perfcntrs.xml.
static constexpr struct PadBlockCounter {
    const char *key;
    uint32_t selector, low;
} padBlockCounters[] = {
    {"GxCycles",     0x0507, 0x031c}, // RBBM_ALWAYS_COUNT
    {"ShaderBusy",   0xae80, 0x03a6},
    {"TextureBusy",  0xb610, 0x038e},
    {"UcheBusy",     0x0e1c, 0x0376},
    {"RenderBusy",   0x8e10, 0x03d6},
    {"CcuBusy",      0x8e18, 0x035c},
};
static constexpr unsigned padBlockCount = sizeof(padBlockCounters) / sizeof(padBlockCounters[0]);
struct PadBlockSample {
    uint64_t startNs, endNs, sequence, resetEpoch, generation, cycles[padBlockCount];
    uint32_t valid;
};
static PadBlockSample padBlockSample;
static uint64_t padBlockDeadline, padNextBlockSample, padBlockEpoch;

static bool padReadBlockCounter(const PadBlockCounter &reg, uint64_t &value)
{
    auto &io = padA750GmuDevice.io;
    uint32_t sel, high, low, last;
    if (padReadA750Cp(&io, reg.selector, &sel) || sel) return false;
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        if (padReadA750Cp(&io, reg.low + 1, &high) ||
            padReadA750Cp(&io, reg.low, &low) ||
            padReadA750Cp(&io, reg.low + 1, &last)) return false;
        if (high != last) continue;
        if (high == UINT32_MAX || padReadA750Cp(&io, reg.selector, &sel) || sel) return false;
        value = uint64_t(high) << 32 | low;
        return true;
    }
    return false;
}

// Called under the submit lock at retirement while GX is powered. A registry
// query requests a short collection window and returns the latest snapshot.
static void padSampleBlockCycles()
{
    if (__atomic_load_n(&padA750ResetInProgress, __ATOMIC_ACQUIRE)) return;
    // Under IFPC, only sample GX block counters while active-load IFPC pause has
    // steadily held keepalive across >= 2 DCVS ticks with zero collapse and GX awake.
    const bool ifpcActive = __atomic_load_n(&padA750IfpcActive, __ATOMIC_ACQUIRE) != 0u;
    if (ifpcActive && !__atomic_load_n(&padA750IfpcPaused, __ATOMIC_ACQUIRE)) return;
    if (!padA750GxAwake()) return;
    const auto now = mach_absolute_time();
    if (now >= __atomic_load_n(&padBlockDeadline, __ATOMIC_RELAXED) || now < padNextBlockSample) return;
    clock_interval_to_deadline(50, kMillisecondScale, &padNextBlockSample);
    if (ifpcActive) padA750KeepaliveSet(true);
    PadBlockSample next{};
    absolutetime_to_nanoseconds(now, &next.startNs);
    next.resetEpoch = __atomic_load_n(&padBlockEpoch, __ATOMIC_ACQUIRE);
    if (!ifpcActive || (__atomic_load_n(&padA750IfpcPaused, __ATOMIC_ACQUIRE) && padA750GxAwake())) {
        for (unsigned i = 0; i < padBlockCount; ++i) {
            if (padReadBlockCounter(padBlockCounters[i], next.cycles[i])) next.valid |= 1u << i;
        }
    }
    if (ifpcActive) padA750KeepaliveSet(false);
    absolutetime_to_nanoseconds(mach_absolute_time(), &next.endNs);
    if (next.resetEpoch != __atomic_load_n(&padBlockEpoch, __ATOMIC_ACQUIRE)) next.valid = 0;
    IOLockLock(padPhaseLock);
    next.sequence = padBlockSample.sequence + 1;
    bool changed = next.valid != padBlockSample.valid || next.resetEpoch != padBlockSample.resetEpoch;
    for (unsigned i = 0; i < padBlockCount; ++i) {
        if ((next.valid & (1u << i)) && next.cycles[i] < padBlockSample.cycles[i]) changed = true;
    }
    next.generation = padBlockSample.generation + unsigned(changed);
    padBlockSample = next;
    IOLockUnlock(padPhaseLock);
}

static bool padSerializeBlockCycles(void *, void *, OSSerialize *serializer)
{
    uint64_t deadline;
    IOLockLock(padPhaseLock);
    const auto sample = padBlockSample;
    clock_interval_to_deadline(4, kSecondScale, &deadline);
    __atomic_store_n(&padBlockDeadline, deadline, __ATOMIC_RELAXED);
    IOLockUnlock(padPhaseLock);
    OSSharedPtr<OSDictionary> data(OSDictionary::withCapacity(padBlockCount + 6), OSNoRetain);
    if (!data) return false;
    const auto put = [&](const char *key, uint64_t value) {
        OSSharedPtr<OSNumber> number(OSNumber::withNumber(value, 64), OSNoRetain);
        return number && data->setObject(key, number.get());
    };
    if (!put("StartNS", sample.startNs) || !put("EndNS", sample.endNs) ||
        !put("Sequence", sample.sequence) || !put("ResetEpoch", sample.resetEpoch) ||
        !put("Generation", sample.generation) || !put("ValidMask", sample.valid)) return false;
    for (unsigned i = 0; i < padBlockCount; ++i) {
        if (!put(padBlockCounters[i].key, sample.cycles[i])) return false;
    }
    return data->serialize(serializer);
}
