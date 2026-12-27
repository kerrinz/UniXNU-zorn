// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "PadA750DcvsSource.h"

// The OnePlus Gen7 driver selects countable 0x20 for XO counter 0. It ticks
// at 19.2 MHz while the GPU is busy, independently of its current GX clock.
static constexpr uint32_t padBusyMask = 0x23b0e, padCounterSelect = 0x1f841;
static constexpr uint32_t padCounterEnable = 0x1f840, padBusyLow = 0x1f844;
static constexpr unsigned padTopLevel = sizeof(padGpuMHz) / sizeof(padGpuMHz[0]) - 1;
static uint32_t padDcvsState, padDcvsPeakMHz, padDcvsBusy;
extern "C" volatile uint32_t opd2404_gpu_busy_pct;
volatile uint32_t opd2404_gpu_busy_pct;
static uint64_t padGpuObservedBusyMs;
static uint32_t padDcvsBcl, padDcvsBclError;
static uint64_t padLastDisplayWait;
static uint32_t padDisplayBoosts;
extern "C" int opd2404_gpu_display_wake;
extern "C" int opd2404_gpu_measured_bw;
extern "C" int opd2404_gpu_ifpc_pause;
extern "C" int opd2404_gpu_min_level;
extern "C" int opd2404_gpu_max_level;
extern "C" int opd2404_gpu_bcl;
static uint64_t padPendingDisplayWait;
static uint64_t padPendingSubmitWake;
static uint32_t padGovernorArmed, padGovernorEarlyWakes, padGovernorEarlyRaises, padGovernorSubmitWakes;
static uint32_t padGovernorHintSamples, padGovernorHintRaises;
static uint64_t padGovernorHintDelayUs;
static uint32_t padRbbmCyclesMHz, padRbbmPeakMHz, padRbbmActiveSamples, padRbbmLastLevel, padRbbmLastBusyPct;
static uint32_t padGpuAverageBwState, padGpuAverageBwVotes;
static uint32_t padBusMeterState, padBusWindows, padBusRejected, padBusMeasuredMBps;
static uint32_t padBusAppliedMBps, padBusOnlyVotes, padBusVoteFailures;
static int padDcvsTemperature, padDcvsTemp0, padDcvsTempMin;
static uint32_t padWarmLimitSamples, padCoolingSamples;
static uint32_t padSensorRetriesRecovered, padInvalidSensors, padInvalidBusySamples, padHotSamples;

extern "C" volatile uint32_t native_adreno_job_time[8];
extern volatile int32_t opd2404_thermal_now[8] __attribute__((weak_import));
extern "C" uint32_t opd2404_display_cadence[11] __attribute__((weak_import));
extern "C" uint32_t opd2404_direct_latches __attribute__((weak_import));
extern "C" volatile uint64_t native_adreno_fence_wake[8];
extern "C" volatile uint32_t native_adreno_vm_fail[4];
extern "C" volatile uint32_t opd2404_smmu_observe_diag[15];
extern "C" volatile uint32_t native_adreno_recovery[8];
extern "C" volatile uint32_t native_adreno_recover_trace[4];
extern "C" volatile uint32_t native_adreno_unstick[15];

// Only the governor submits HFI votes. The display workloop coalesces retries
// for its current sampling interval and wakes the governor if it can accelerate.
static void padSignalDisplayWait()
{
    const uint64_t now = mach_absolute_time();
    __atomic_store_n(&padLastDisplayWait, now, __ATOMIC_RELAXED);
    uint64_t empty = 0;
    if (__atomic_compare_exchange_n(&padPendingDisplayWait, &empty, now, false,
            __ATOMIC_SEQ_CST, __ATOMIC_RELAXED) && __atomic_load_n(&padGovernorArmed, __ATOMIC_SEQ_CST))
        thread_wakeup(event_t(&padGovernorArmed));
}

// Fast cold-start wakeup when a GPU submission arrives while GX is parked at idle
// clocks (<= level 5 / 500 MHz). Zero overhead once GPU is already >= level 6 (578+ MHz).
static void padNotifyGpuSubmit()
{
    if (!__atomic_load_n(&padA750GraphicsReady, __ATOMIC_RELAXED)) return;
    if (__atomic_load_n(&native_gpu_dcvs[1], __ATOMIC_RELAXED) > 5u) return;
    const uint64_t now = mach_absolute_time();
    uint64_t empty = 0;
    if (__atomic_compare_exchange_n(&padPendingSubmitWake, &empty, now, false,
            __ATOMIC_SEQ_CST, __ATOMIC_RELAXED) && __atomic_load_n(&padGovernorArmed, __ATOMIC_SEQ_CST))
        thread_wakeup(event_t(&padGovernorArmed));
}

static bool padWaitForDisplayDemand(bool eligible, unsigned intervalMs, uint64_t previousTime)
{
    if (!eligible || !__atomic_load_n(&opd2404_gpu_display_wake, __ATOMIC_RELAXED)) {
        IOSleep(intervalMs);
        return false;
    }
    uint64_t deadline;
    clock_interval_to_deadline(intervalMs, kMillisecondScale, &deadline);
    if (assert_wait_deadline(event_t(&padGovernorArmed), THREAD_UNINT, deadline) != THREAD_WAITING)
        return false;
    __atomic_store_n(&padGovernorArmed, 1u, __ATOMIC_SEQ_CST);
    bool early = true;
    if (__atomic_load_n(&padPendingDisplayWait, __ATOMIC_SEQ_CST) ||
        __atomic_load_n(&padPendingSubmitWake, __ATOMIC_SEQ_CST))
        clear_wait(current_thread(), THREAD_AWAKENED);
    else
        early = thread_block(THREAD_CONTINUE_NULL) == THREAD_AWAKENED;
    __atomic_store_n(&padGovernorArmed, 0u, __ATOMIC_RELEASE);
    if (!early || mach_absolute_time() >= deadline) return false;
    // Cold-start submit wakeup needs immediate HFI boost (skip the 2 ms counter integration delay).
    if (__atomic_load_n(&padPendingSubmitWake, __ATOMIC_ACQUIRE)) {
        __atomic_add_fetch(&padGovernorSubmitWakes, 1u, __ATOMIC_RELAXED);
        return true;
    }
    // Preserve a useful integration interval for the 19.2 MHz busy counter.
    uint64_t minimum;
    nanoseconds_to_absolutetime(2000000, &minimum);
    if (mach_absolute_time() - previousTime < minimum &&
        assert_wait_deadline(event_t(&padPendingDisplayWait), THREAD_UNINT, previousTime + minimum) == THREAD_WAITING)
        thread_block(THREAD_CONTINUE_NULL);
    __atomic_add_fetch(&padGovernorEarlyWakes, 1u, __ATOMIC_RELAXED);
    return true;
}

static bool padSerializeGovernor(void *, void *, OSSerialize *serializer)
{
    OSSharedPtr<OSDictionary> sample(OSDictionary::withCapacity(48), OSNoRetain);
    if (!sample) return false;
    const struct { const char *name; uint64_t value; } fields[] = {
        {"DisplayWakeEnabled", uint64_t(__atomic_load_n(&opd2404_gpu_display_wake, __ATOMIC_RELAXED))},
        {"EarlyWakes", __atomic_load_n(&padGovernorEarlyWakes, __ATOMIC_RELAXED)},
        {"EarlyRaises", __atomic_load_n(&padGovernorEarlyRaises, __ATOMIC_RELAXED)},
        {"HintSamples", __atomic_load_n(&padGovernorHintSamples, __ATOMIC_RELAXED)},
        {"HintRaises", __atomic_load_n(&padGovernorHintRaises, __ATOMIC_RELAXED)},
        {"HintDelayUS", __atomic_load_n(&padGovernorHintDelayUs, __ATOMIC_RELAXED)},
        {"MeasuredBandwidthEnabled", uint64_t(__atomic_load_n(&opd2404_gpu_measured_bw, __ATOMIC_RELAXED))},
        {"BusMeterState", __atomic_load_n(&padBusMeterState, __ATOMIC_RELAXED)},
        {"BusWindows", __atomic_load_n(&padBusWindows, __ATOMIC_RELAXED)},
        {"BusRejectedWindows", __atomic_load_n(&padBusRejected, __ATOMIC_RELAXED)},
        {"BusMeasuredMBps", __atomic_load_n(&padBusMeasuredMBps, __ATOMIC_RELAXED)},
        {"BusAppliedMBps", __atomic_load_n(&padBusAppliedMBps, __ATOMIC_RELAXED)},
        {"BusOnlyVotes", __atomic_load_n(&padBusOnlyVotes, __ATOMIC_RELAXED)},
        {"BusVoteFailures", __atomic_load_n(&padBusVoteFailures, __ATOMIC_RELAXED)},
        {"AcdState", __atomic_load_n(&padA750AcdState, __ATOMIC_RELAXED)},
        {"AcdQmpStage", __atomic_load_n(&padA750AcdQmpStage, __ATOMIC_RELAXED)},
        {"AcdHfiError", __atomic_load_n(&padA750AcdHfiError, __ATOMIC_RELAXED)},
        {"IfpcState", __atomic_load_n(&padA750IfpcState, __ATOMIC_RELAXED)},
        {"IfpcHfiError", __atomic_load_n(&padA750IfpcHfiError, __ATOMIC_RELAXED)},
        {"IfpcActive", __atomic_load_n(&padA750IfpcActive, __ATOMIC_RELAXED)},
        {"IfpcPaused", __atomic_load_n(&padA750IfpcPaused, __ATOMIC_RELAXED)},
        {"IfpcCount", __atomic_load_n(&padA750IfpcCount, __ATOMIC_RELAXED)},
        {"GfxPwrClkStatus", __atomic_load_n(&padA750GfxPwrClkStatus, __ATOMIC_RELAXED)},
        {"WptrFenceDrops", uint64_t(native_adreno_wptr_fence[1])},
        {"WptrFenceRetries", uint64_t(native_adreno_wptr_fence[2])},
        {"WptrFenceGaveUp", uint64_t(native_adreno_wptr_fence[3])},
        {"RecoverHangs", uint64_t(native_adreno_recovery[0])},
        {"RecoverRestarts", uint64_t(native_adreno_recovery[1])},
        {"RecoverFails", uint64_t(native_adreno_recovery[2])},
        {"RecoverStep", uint64_t(native_adreno_recover_trace[0])},
        {"RecoverStatus", uint64_t(native_adreno_recover_trace[1])},
        {"UnstickKicks", uint64_t(native_adreno_unstick[0])},
        {"UnstickDrains", uint64_t(native_adreno_unstick[4])},
        {"FenceErrCleared", __atomic_load_n(&padA750FenceErrCleared, __ATOMIC_RELAXED)},
        {"LlccGpuStage", uint64_t(padGpuCache.stage)},
        {"LlccHtwStage", uint64_t(padGpuHtwCache.stage)},
        {"LlccWrscEn", uint64_t(padGpuCache.wrscEn)},
        {"LlccWrscCacheEn", uint64_t(padGpuCache.writeMask)},
        {"GbifCxBefore", __atomic_load_n(&padA750GbifCxBefore, __ATOMIC_ACQUIRE)},
        {"GbifCxAfter", __atomic_load_n(&padA750GbifCxAfter, __ATOMIC_ACQUIRE)},
        {"GbifQsb0Before", __atomic_load_n(&padA750GbifQsb0Before, __ATOMIC_ACQUIRE)},
        {"GbifQsb0After", __atomic_load_n(&padA750GbifQsb0After, __ATOMIC_ACQUIRE)},
        {"GpuActlrBefore", __atomic_load_n(&padA750GpuActlrBefore, __ATOMIC_ACQUIRE)},
        {"GpuActlr", __atomic_load_n(&padA750GpuActlr, __ATOMIC_ACQUIRE)},
        {"GpuMair0", __atomic_load_n(&padA750GpuMair0, __ATOMIC_ACQUIRE)},
        {"RbbmCyclesMHz", __atomic_load_n(&padRbbmCyclesMHz, __ATOMIC_RELAXED)},
        {"RbbmLastLevel", __atomic_load_n(&padRbbmLastLevel, __ATOMIC_RELAXED)},
        {"RbbmLastBusyPct", __atomic_load_n(&padRbbmLastBusyPct, __ATOMIC_RELAXED)},
        {"BclState", __atomic_load_n(&padDcvsBcl, __ATOMIC_RELAXED)},
        {"RbbmActiveSamples", __atomic_load_n(&padRbbmActiveSamples, __ATOMIC_RELAXED)}
    };
    for (const auto &field : fields) {
        OSSharedPtr<OSNumber> value(OSNumber::withNumber(field.value, 64), OSNoRetain);
        if (!value || !sample->setObject(field.name, value.get())) return false;
    }
    return sample->serialize(serializer);
}

static bool padSerializeFenceTiming(void *, void *, OSSerialize *serializer)
{
    // Sample existing native completion counters on demand, including the
    // periodic recovery pass that may wake a user waiting for a fence.
    uint64_t uptime;
    absolutetime_to_nanoseconds(mach_absolute_time(), &uptime);
    const struct { const char *key; uint64_t value; } fields[] = {
        {"UptimeNS", uptime},
        {"FenceIRQs", native_adreno_fence_wake[1]},
        {"CompletionPasses", native_adreno_fence_wake[2]},
        {"IRQWaitersWoken", native_adreno_fence_wake[3]},
        {"WaitsSlept", native_adreno_fence_wake[4]},
        {"DeadlineExpiries", native_adreno_fence_wake[5]},
        {"PeriodicWaitersWoken", native_adreno_fence_wake[6]},
        {"RingWakeCalls", __atomic_load_n(&padGpuIdleWakeGeneration, __ATOMIC_RELAXED)},
        {"RingSleeps", __atomic_load_n(&padGpuIdleSleeps, __ATOMIC_RELAXED)},
        {"RingTimeouts", __atomic_load_n(&padGpuIdleTimeouts, __ATOMIC_RELAXED)},
    };
    OSSharedPtr<OSDictionary> sample(OSDictionary::withCapacity(sizeof(fields) / sizeof(fields[0])), OSNoRetain);
    if (!sample) return false;
    for (const auto &field : fields) {
        OSSharedPtr<OSNumber> value(OSNumber::withNumber(field.value, 64), OSNoRetain);
        if (!value || !sample->setObject(field.key, value.get())) return false;
    }
    return sample->serialize(serializer);
}

static bool padSerializeGpuTiming(void *, void *, OSSerialize *serializer)
{
    auto *sample = OSDictionary::withCapacity(32);
    if (!sample) return false;
    auto setNumber = [&](const char *key, uint64_t value, unsigned bits) {
        auto *number = OSNumber::withNumber(value, bits);
        if (!number) return false;
        const bool stored = sample->setObject(key, number);
        number->release();
        return stored;
    };
    // The governor publishes validated wall and busy milliseconds in the same word.
    // Retirement counts include software-timed jobs when a CP timestamp is missing.
    const uint64_t activity = __atomic_load_n(&padGpuObservedBusyMs, __ATOMIC_RELAXED);
    const uint32_t currentLevel = native_gpu_dcvs[1];
    const uint32_t currentMHz = currentLevel <= padTopLevel ? padGpuMHz[currentLevel] : 0;
    const int tempDeciC = __atomic_load_n(&padDcvsTemperature, __ATOMIC_RELAXED);
    uint32_t jobs[5];
    for (unsigned i = 0; i < 5; ++i) jobs[i] = native_adreno_job_time[i];
    uint64_t uptime = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &uptime);
    const bool ok = setNumber("UptimeNS", uptime, 64) &&
        setNumber("ObservedMS", uint32_t(activity >> 32), 32) &&
        setNumber("BusyMS", uint32_t(activity), 32) &&
        setNumber("TimedJobs", jobs[0], 32) &&
        setNumber("CPStampedJobs", jobs[1], 32) &&
        setNumber("JobsOver8MS", jobs[2], 32) &&
        setNumber("JobsOver16MS", jobs[3], 32) &&
        setNumber("JobsOver33MS", jobs[4], 32) &&
        setNumber("CoolingSamples", __atomic_load_n(&padCoolingSamples, __ATOMIC_RELAXED), 32) &&
        setNumber("WarmLimitedSamples", __atomic_load_n(&padWarmLimitSamples, __ATOMIC_RELAXED), 32) &&
        setNumber("HotSamples", __atomic_load_n(&padHotSamples, __ATOMIC_RELAXED), 32) &&
        setNumber("CurrentLevel", currentLevel, 32) &&
        setNumber("CurrentMHz", currentMHz, 32) &&
        setNumber("PeakMHz", __atomic_load_n(&padDcvsPeakMHz, __ATOMIC_RELAXED), 32) &&
        setNumber("BusyPct", __atomic_load_n(&padDcvsBusy, __ATOMIC_RELAXED), 32) &&
        setNumber("TempDeciC", uint64_t(int64_t(tempDeciC)), 64) &&
        setNumber("Temp0DeciC", uint64_t(int64_t(__atomic_load_n(&padDcvsTemp0, __ATOMIC_RELAXED))), 64) &&
        setNumber("TempMinDeciC", uint64_t(int64_t(__atomic_load_n(&padDcvsTempMin, __ATOMIC_RELAXED))), 64) &&
        setNumber("IrqFaultStatus", __atomic_load_n(&padA750GpuIrqFaultStatus, __ATOMIC_RELAXED), 32) &&
        setNumber("IrqCpStatus", __atomic_load_n(&padA750GpuIrqCpStatus, __ATOMIC_RELAXED), 32) &&
        setNumber("IrqCpProtect", __atomic_load_n(&padA750GpuIrqCpProtect, __ATOMIC_RELAXED), 32) &&
        setNumber("IrqCpHwFault", __atomic_load_n(&padA750GpuIrqCpHwFault, __ATOMIC_RELAXED), 32) &&
        setNumber("IrqRbbmStatus", __atomic_load_n(&padA750GpuIrqRbbmStatus, __ATOMIC_RELAXED), 32) &&
        setNumber("IrqStormMasked", __atomic_load_n(&padA750GpuIrqStormMasked, __ATOMIC_RELAXED), 32) &&
        setNumber("ContextFault", __atomic_load_n(&padA750GpuContextFault, __ATOMIC_RELAXED), 32) &&
        setNumber("ContextFaultCount", __atomic_load_n(&padA750GpuContextFaultCount, __ATOMIC_RELAXED), 32) &&
        setNumber("ContextFaultFar", __atomic_load_n(&padA750GpuContextFaultFar, __ATOMIC_RELAXED), 64) &&
        setNumber("ContextFaultSyn0", __atomic_load_n(&padA750GpuContextFaultSyn0, __ATOMIC_RELAXED), 32) &&
        setNumber("ContextFaultSyn1", __atomic_load_n(&padA750GpuContextFaultSyn1, __ATOMIC_RELAXED), 32) &&
        setNumber("ContextFaultFence", __atomic_load_n(&padA750GpuContextFaultFence, __ATOMIC_RELAXED), 32) &&
        setNumber("VmFailCount", native_adreno_vm_fail[0], 32) &&
        setNumber("VmFailStatus", native_adreno_vm_fail[1], 32) &&
        setNumber("VmFailLine", native_adreno_vm_fail[2], 32) &&
        setNumber("VmFailDetached", native_adreno_vm_fail[3], 32) &&
        setNumber("SmmuTransientRetries", opd2404_smmu_observe_diag[0], 32) &&
        setNumber("SmmuTransientCtxRetries", opd2404_smmu_observe_diag[12], 32) &&
        setNumber("SmmuTransientMaxAttempts", opd2404_smmu_observe_diag[2], 32) &&
        setNumber("SmmuTransientLastTcr", opd2404_smmu_observe_diag[4] ? opd2404_smmu_observe_diag[4] : opd2404_smmu_observe_diag[13], 32) &&
        setNumber("SmmuTransientLastSctlr", opd2404_smmu_observe_diag[6] ? opd2404_smmu_observe_diag[6] : opd2404_smmu_observe_diag[14], 32) &&
        setNumber("SmmuTransientLastScr0", opd2404_smmu_observe_diag[3], 32) &&
        sample->serialize(serializer);
    sample->release();
    return ok;
}

static bool padGpuTemperature(uintptr_t base, int &hottest)
{
    hottest = -400;
    int coolest = 1500;
    int temp0 = -400;
    // Signed deci-Celsius. The bound stock thermal zones use TSENS2 IDs 1..8 (gpuss-0..7).
    for (unsigned id = 1; id <= 8; ++id) {
        const unsigned offset = 0xa0 + 4 * id;
        constexpr uint32_t valid = 1u << 21;
        uint32_t value = read32(base, offset);
        // The stock TSENS2 driver can catch a conversion in progress. It
        // samples the same status register up to three times. Require VALID
        // on the accepted sample, including the last attempt.
        const bool retry = !(value & valid);
        for (unsigned attempt = 1; !(value & valid) && attempt < 3; ++attempt)
            value = read32(base, offset);
        if (value == UINT32_MAX || !(value & valid)) return false;
        int temperature = value & 0xfff;
        if (temperature & 0x800) temperature -= 4096;
        if (temperature < -400 || temperature > 1500) return false;
        if (retry) __atomic_fetch_add(&padSensorRetriesRecovered, 1u, __ATOMIC_RELAXED);
        if (id == 1) temp0 = temperature;
        if (temperature > hottest) hottest = temperature;
        if (temperature < coolest) coolest = temperature;
    }
    __atomic_store_n(&padDcvsTemperature, hottest, __ATOMIC_RELAXED);
    __atomic_store_n(&padDcvsTemp0, temp0, __ATOMIC_RELAXED);
    __atomic_store_n(&padDcvsTempMin, coolest, __ATOMIC_RELAXED);
    return true;
}

static constexpr unsigned padDdrLevels = sizeof(padGpuDdrKbps) / sizeof(padGpuDdrKbps[0]);
static constexpr uint64_t padFullDdrKbps = uint64_t(padGpuDdrKbps[padDdrLevels - 1]) * 4;

// Gen7.9.1 GBIF PERF slots on this tablet count AXI1/0 writes and AXI1/0
// reads. The separate GBIF power counters share the enable register.
struct PadGpuBusMeter {
    static constexpr unsigned enableReg = 0x3cc0, selectReg = 0x3cc2, low0 = 0x3cc4;
    static constexpr unsigned beatSelectors = 47 | (46u << 8) | (35u << 16) | (34u << 24);
    uint32_t savedSelect = 0, previous[4]{};
    uint64_t start = 0;
    bool owned = false, valid = false;
    uint32_t mbps = 0;

    bool read(unsigned reg, uint32_t &value) {
        auto &io = padA750GmuDevice.io;
        return !io.read32(io.cookie, ShengGmuGpu, reg * 4, &value);
    }
    bool write(unsigned reg, uint32_t value) {
        auto &io = padA750GmuDevice.io;
        return !io.write32(io.cookie, ShengGmuGpu, reg * 4, value) && !io.barrier(io.cookie);
    }
    void release() {
        uint32_t enabled, selection;
        if (owned && read(selectReg, selection) && selection == beatSelectors &&
            read(enableReg, enabled) && enabled != UINT32_MAX && write(enableReg, enabled & ~15u))
            (void)write(selectReg, savedSelect);
        owned = valid = false;
    }
    bool prepare() {
        uint32_t enabled;
        if (!read(enableReg, enabled) || enabled == UINT32_MAX || !read(selectReg, savedSelect))
            return false;
        if (enabled & 15u)
            return (enabled & 15u) == 15u && savedSelect == beatSelectors;
        owned = true;
        // Use deltas from a fresh baseline. No counter reset is needed.
        return write(selectReg, beatSelectors) && write(enableReg, enabled | 15u);
    }
    bool sample(uint64_t now) {
        uint64_t ns = 0;
        if (start) absolutetime_to_nanoseconds(now - start, &ns);
        if (start && ns < 50000000) return true;
        uint32_t enabled, selection;
        if (!read(enableReg, enabled) || enabled == UINT32_MAX || (enabled & 15u) != 15u ||
            !read(selectReg, selection) || selection != beatSelectors) return false;
        uint64_t beats = 0;
        for (unsigned i = 0; i < 4; ++i) {
            uint32_t current;
            if (!read(low0 + i, current)) return false;
            beats += uint32_t(current - previous[i]);
            previous[i] = current;
        }
        start = now;
        // At 66 GB/s even one channel cannot wrap its low word in 200 ms.
        // A domain reset or scheduling gap invalidates the affected window.
        valid = ns && ns <= 200000000 && beats * 32 <= (ns / 1000 + 1) * padFullDdrKbps / 1000;
        if (valid) {
            const uint64_t wholeBeatsPerUs = beats / (ns / 1000);
            const uint32_t measured = uint32_t((wholeBeatsPerUs * 32 * 1000000) >> 20);
            mbps = ((measured + 49) / 50) * 50;
            __atomic_store_n(&padBusMeasuredMBps, mbps, __ATOMIC_RELAXED);
            __atomic_add_fetch(&padBusWindows, 1u, __ATOMIC_RELAXED);
        } else if (ns) __atomic_add_fetch(&padBusRejected, 1u, __ATOMIC_RELAXED);
        return true;
    }
};

static bool padGpuVote(unsigned level, uint32_t measuredMBps = 0)
{
    unsigned bandwidth = 0;
    if (ShengGmuPerfVote(level, &bandwidth) != level || !bandwidth) return false;
    uint32_t busVote = bandwidth;
    if (padGpuAverageBwState == 2) {
        if (bandwidth >= padDdrLevels) return false;
        // kgsl_bus uses 25% of IB for a zero/default measurement.
        if (!measuredMBps) measuredMBps = uint32_t(uint64_t(padGpuDdrKbps[bandwidth]) * 25 / 100000);
        const uint32_t quantized = measuredMBps >= padFullDdrKbps / 1000 ? 0xfffe :
            uint32_t(uint64_t(measuredMBps) * 1000 * 65536 / padFullDdrKbps);
        busVote |= ((quantized ? quantized : 1) << 16) | 0x100;
    }
    const uint32_t vote[] = {1, level, busVote};
    uint32_t header = 0, error = 0;
    if (padA750HfiExchange(30, vote, 3, header, error) != AdrenoHfiSuccess || error) return false;
    if (padGpuAverageBwState == 2) {
        ++padGpuAverageBwVotes;
        __atomic_store_n(&padBusAppliedMBps, measuredMBps, __ATOMIC_RELAXED);
    }
    native_gpu_dcvs[1] = level;
    native_gpu_dcvs[2] = native_gpu_dcvs[2] + 1;
    if (padGpuMHz[level] > __atomic_load_n(&padDcvsPeakMHz, __ATOMIC_RELAXED))
        __atomic_store_n(&padDcvsPeakMHz, padGpuMHz[level], __ATOMIC_RELAXED);
    return true;
}

static void padGovernA750()
{
    auto thermal = padMapA750Mmio(padGpuThermalBase, 0x100);
    int temperature = 0;
    if (!thermal) {
        __atomic_store_n(&padDcvsState, 5u, __ATOMIC_RELAXED);
        return;
    }
    // TSENS may start converting after GX becomes available. Keep the boot
    // vote until all eight stock zones have supplied valid temperatures.
    for (unsigned delayMs = 32; !padGpuTemperature(thermal->getVirtualAddress(), temperature);) {
        IOSleep(delayMs);
        if (delayMs < 1024) delayMs *= 2;
    }
    __atomic_store_n(&padDcvsState, 2u, __ATOMIC_RELAXED);
    uint32_t selected = 0, enabled = 0, mask = 0, previous = 0;
    if (!padA750HfiHealthy() || padReadA750HfiCore(padCounterSelect, selected) ||
        padReadA750HfiCore(padCounterEnable, enabled) || padReadA750HfiCore(padBusyMask, mask) ||
        enabled == UINT32_MAX || selected == UINT32_MAX || mask == UINT32_MAX) return;
    if ((enabled & 1) && ((selected & 0xff) != 0x20 || mask != 0xff000000)) return;
    if (!(enabled & 1) && (padWriteA750HfiCore(padBusyMask, 0xff000000) ||
        padWriteA750HfiCore(padCounterSelect, (selected & ~0xffu) | 0x20) ||
        padWriteA750HfiCore(padCounterEnable, enabled | 1))) return;
    if (padReadA750HfiCore(padBusyLow, previous)) return;
    uint32_t prevIfpc = 0;
    (void)padReadA750HfiCore(kPadGmuRegPwrCntXo4Low, prevIfpc);
    uint64_t previousTime = mach_absolute_time(), quiet = 0, window = 0, busyWindow = 0;
    uint64_t observedNs = 0, gpuBusyNs = 0, stepCooldownNs = 0;
    constexpr unsigned kRingCap = 32u;
    uint64_t ringBusy[kRingCap] = {}, ringNs[kRingCap] = {};
    uint32_t ringOver8[kRingCap] = {};
    uint32_t ringFenceMiss[kRingCap] = {};
    uint32_t ringBeforeMiss[kRingCap] = {};
    uint32_t ringLatches[kRingCap] = {};
    uint32_t prevOver8 = native_adreno_job_time[2];
    uint32_t prevBeforeMiss = &opd2404_display_cadence
        ? __atomic_load_n(&opd2404_display_cadence[6], __ATOMIC_RELAXED) : 0u;
    uint32_t prevFenceMiss = &opd2404_display_cadence
        ? __atomic_load_n(&opd2404_display_cadence[7], __ATOMIC_RELAXED) : 0u;
    uint32_t prevLatches = &opd2404_direct_latches
        ? __atomic_load_n(&opd2404_direct_latches, __ATOMIC_RELAXED) : 0u;
    uint64_t lastSwapAbs = 0, uiAnimHoldUntil = 0, uiAnimHoldAbs = 0;
    nanoseconds_to_absolutetime(250000000ull, &uiAnimHoldAbs);
    unsigned ringIdx = 0;
    uint64_t residency[padTopLevel + 1] = {};
    uint32_t previousCycles = 0;
    unsigned previousLevel = 0;
    bool haveCycles = false;
    bool cooling = false;
    unsigned thermalCap = padTopLevel;
    uint64_t thermalHotNs = 0;
    uint64_t thermalCoolNs = 0;
    uint64_t thermalTrendNs = 0;
    int thermalRefTemp = 0;
    unsigned cpuYieldCap = padTopLevel;
    uint64_t cpuYieldHotNs = 0;
    uint64_t cpuYieldCoolNs = 0;
    unsigned level = 1;
    unsigned ceiling = 4, extended = 0, average = 0;
    PE_get_default("opd2404-gpu-stock-dvfs", &extended, sizeof(extended));
    PE_get_default("opd2404-gpu-average-bw", &average, sizeof(average));
    native_gpu_dcvs[0] = 1;
    __atomic_store_n(&padDcvsState, 3u, __ATOMIC_RELAXED);
    __atomic_store_n(&padDcvsPeakMHz, padGpuMHz[level], __ATOMIC_RELAXED);
    bool eligible = false;
    bool ifpcPaused = false;
    bool autoIfpcPause = false;
    uint64_t ifpcIdleNs = 0;
    unsigned ifpcSteadyTicks = 0;
    PadGpuBusMeter meter{};
    uint32_t lastMeasured = 0;
    unsigned consecutiveVoteFails = 0;
    uint64_t fullBusyNs = 0;
    for (;;) {
        const bool manualPause = __atomic_load_n(&opd2404_gpu_ifpc_pause, __ATOMIC_RELAXED) != 0;
        const bool wantPause = manualPause || autoIfpcPause;
        if (wantPause != ifpcPaused) {
            if (!wantPause) {
                __atomic_store_n(&padA750IfpcPaused, 0u, __ATOMIC_RELEASE);
                ifpcSteadyTicks = 0;
            }
            padA750KeepaliveSet(wantPause);
            ifpcPaused = wantPause;
            if (wantPause) ifpcSteadyTicks = 0;
        }
        const bool early = padWaitForDisplayDemand(eligible, extended ? 12 : 32, previousTime);
        uint32_t ticks = 0;
        if (!padA750HfiHealthy() || padReadA750HfiCore(padBusyLow, ticks)) break;
        const uint64_t firstHint = __atomic_exchange_n(&padPendingDisplayWait, uint64_t(0), __ATOMIC_ACQ_REL);
        const uint64_t submitWake = __atomic_exchange_n(&padPendingSubmitWake, uint64_t(0), __ATOMIC_ACQ_REL);
        const uint64_t now = mach_absolute_time();
        if (firstHint) {
            uint64_t delay;
            absolutetime_to_nanoseconds(now - firstHint, &delay);
            __atomic_add_fetch(&padGovernorHintDelayUs, delay / 1000, __ATOMIC_RELAXED);
            __atomic_add_fetch(&padGovernorHintSamples, 1u, __ATOMIC_RELAXED);
        }
        uint64_t ns = 0;
        absolutetime_to_nanoseconds(now - previousTime, &ns);
        const uint64_t busyNs = uint64_t(uint32_t(ticks - previous)) * 625 / 12;
        previous = ticks;
        previousTime = now;
        // Drop to the stock floor on a missing sensor or an anomalous counter.
        const bool validBusy = ns && ns <= 1000000000 && busyNs <= ns + 1000000;
        const bool observed = validBusy && padGpuTemperature(thermal->getVirtualAddress(), temperature);
        // Match stock OPD2404 Android step_wise thermal governor on thermal_zone41..48:
        // - Stock 95.0 C trip (`padGpuTrip`) steps ceiling down 1 OPP level per 150 ms
        //   (903 -> 834 -> 770 -> 720 -> ... MHz) while preserving active DRAM BW voting,
        //   instead of bang-bang slamming to 231 MHz / 534 MB/s and oscillating back to 903 MHz.
        // - Emergency hard cutoff on missing sensor or >= 105.0 C (still 10 C below 115 C HW crit).
        constexpr int coolingTemperature = padGpuTrip;
        constexpr int resumeTemperature = coolingTemperature - padGpuHysteresis;
        constexpr int emergencyTemperature = padGpuTrip + 100;
        if (!validBusy) __atomic_fetch_add(&padInvalidBusySamples, 1u, __ATOMIC_RELAXED);
        else if (!observed) __atomic_fetch_add(&padInvalidSensors, 1u, __ATOMIC_RELAXED);
        else if (temperature >= coolingTemperature)
            __atomic_fetch_add(&padHotSamples, 1u, __ATOMIC_RELAXED);
        if (!observed || temperature >= emergencyTemperature) {
            cooling = true;
            thermalCap = 1u;
            thermalHotNs = 0;
            thermalCoolNs = 0;
            thermalTrendNs = 0;
            thermalRefTemp = temperature;
            cpuYieldCap = ceiling;
            cpuYieldHotNs = 0;
            cpuYieldCoolNs = 0;
        } else {
            if (cooling && temperature <= resumeTemperature) {
                cooling = false;
                thermalCap = ceiling >= 2u ? ceiling - 1u : 1u;
                thermalHotNs = 0;
                thermalCoolNs = 0;
                thermalTrendNs = 0;
                thermalRefTemp = temperature;
            }
            if (!cooling && extended) {
                if (thermalRefTemp == 0) thermalRefTemp = temperature;
                if (temperature >= coolingTemperature) {
                    __atomic_fetch_add(&padCoolingSamples, 1u, __ATOMIC_RELAXED);
                    thermalCoolNs = 0;
                    // Match stock OPD2404 Android gov_step_wise.c trend-aware control on
                    // tj_cfg = 95.0 C / hysteresis = 5.0 C:
                    // - First step from ceiling drops 1 OPP after 24 ms sustained >= 95.0 C.
                    // - Subsequent steps ONLY drop 1 OPP per 150 ms (100 ms if >= 98.0 C) when
                    //   temperature is rising or flat (>= thermalRefTemp). If temperature is
                    //   actively dropping while >= 95.0 C, HOLD thermalCap instead of slamming
                    //   down to 578 MHz on transient hot-spot spikes.
                    if (thermalCap >= ceiling) {
                        thermalHotNs += ns;
                        if (thermalHotNs >= 24000000ull) {
                            if (thermalCap > 1u) --thermalCap;
                            thermalHotNs = 0;
                            thermalTrendNs = 0;
                            thermalRefTemp = temperature;
                        }
                    } else if (temperature >= thermalRefTemp) {
                        thermalHotNs += ns;
                        thermalTrendNs = 0;
                        const uint64_t downWindow =
                            (temperature >= coolingTemperature + 30) ? 100000000ull : 150000000ull;
                        if (thermalHotNs >= downWindow) {
                            if (thermalCap > 1u) --thermalCap;
                            thermalHotNs = 0;
                            thermalRefTemp = temperature;
                        }
                    } else {
                        // Actively cooling while still >= 95.0 C: hold current OPP cap.
                        thermalHotNs = 0;
                        thermalTrendNs += ns;
                        if (thermalTrendNs >= 150000000ull) {
                            thermalRefTemp = temperature;
                            thermalTrendNs = 0;
                        }
                    }
                } else if (temperature <= resumeTemperature) {
                    // Below stock 5.0 C hysteresis (<= 90.0 C): release thermal ceiling fully.
                    thermalHotNs = 0;
                    thermalCoolNs = 0;
                    thermalTrendNs = 0;
                    thermalRefTemp = temperature;
                    thermalCap = ceiling;
                } else {
                    // 90.1..94.9 C: below trip. Match Android step_wise recovery by stepping
                    // UP +1 OPP every 100 ms when <= 94.0 C or actively dropping (< thermalRefTemp),
                    // tracking stock Android's 903 <-> 834 <-> 770 MHz equilibrium at 93.4-94.6 C.
                    thermalHotNs = 0;
                    thermalTrendNs += ns;
                    if (temperature <= coolingTemperature - 10 || temperature < thermalRefTemp) {
                        thermalCoolNs += ns;
                        if (thermalCap < ceiling && thermalCoolNs >= 100000000ull) {
                            ++thermalCap;
                            thermalCoolNs = 0;
                            thermalTrendNs = 0;
                            thermalRefTemp = temperature;
                        }
                    } else {
                        thermalCoolNs = 0;
                    }
                    if (thermalTrendNs >= 100000000ull) {
                        thermalRefTemp = temperature;
                        thermalTrendNs = 0;
                    }
                    if (thermalCap > ceiling) thermalCap = ceiling;
                }
            }
        }
        const uint64_t busy = observed ? (busyNs < ns ? busyNs : ns) : 0;
        const unsigned percent = observed ? unsigned(busy * 100 / ns) : 0;
        // True ~64 ms time-windowed rolling average (matching Android KGSL msm-adreno-tz)
        // across up to 32 ticks so early display wakes (~2-4 ms) cannot shrink the window
        // down to a single 60 FPS busy burst and falsely pin 903 MHz at 40% real load!
        const uint32_t curOver8 = native_adreno_job_time[2];
        const uint32_t over8Delta = uint32_t(curOver8 - prevOver8);
        prevOver8 = curOver8;
        const uint32_t curBeforeMiss = &opd2404_display_cadence
            ? __atomic_load_n(&opd2404_display_cadence[6], __ATOMIC_RELAXED) : 0u;
        const uint32_t beforeMissDelta = uint32_t(curBeforeMiss - prevBeforeMiss);
        prevBeforeMiss = curBeforeMiss;
        const uint32_t curFenceMiss = &opd2404_display_cadence
            ? __atomic_load_n(&opd2404_display_cadence[7], __ATOMIC_RELAXED) : 0u;
        const uint32_t fenceMissDelta = uint32_t(curFenceMiss - prevFenceMiss);
        prevFenceMiss = curFenceMiss;
        const uint32_t curLatches = &opd2404_direct_latches
            ? __atomic_load_n(&opd2404_direct_latches, __ATOMIC_RELAXED) : 0u;
        const uint32_t latchDelta = uint32_t(curLatches - prevLatches);
        prevLatches = curLatches;
        if (latchDelta) lastSwapAbs = now;
        if (observed) {
            ringBusy[ringIdx] = busy;
            ringNs[ringIdx] = ns;
            ringOver8[ringIdx] = over8Delta;
            ringFenceMiss[ringIdx] = fenceMissDelta;
            ringBeforeMiss[ringIdx] = beforeMissDelta;
            ringLatches[ringIdx] = latchDelta;
            ringIdx = (ringIdx + 1u) & (kRingCap - 1u);
            stepCooldownNs += ns;
        }
        uint64_t sumBusy = 0, sumNs = 0;
        uint32_t sumOver8 = 0, sumFenceMiss = 0, sumBeforeMiss = 0, sumLatches = 0;
        for (unsigned r = 0; r < kRingCap; ++r) {
            const unsigned idx = (ringIdx - 1u - r) & (kRingCap - 1u);
            if (!ringNs[idx]) break;
            sumBusy += ringBusy[idx];
            sumNs += ringNs[idx];
            sumOver8 += ringOver8[idx];
            sumFenceMiss += ringFenceMiss[idx];
            sumBeforeMiss += ringBeforeMiss[idx];
            sumLatches += ringLatches[idx];
            if (sumNs >= 64000000ull) break;
        }
        const unsigned avgPct = (observed && sumNs) ? unsigned(sumBusy * 100 / sumNs) : percent;
        if (observed && percent >= 92) fullBusyNs += ns;
        else fullBusyNs = 0;
        __atomic_store_n(&padDcvsBusy, avgPct, __ATOMIC_RELAXED);
        __atomic_store_n(&opd2404_gpu_busy_pct, avgPct, __ATOMIC_RELAXED);
        // Observe CX-domain IFPC collapse count (XOCLK_4) and GX power/clock state.
        uint32_t curIfpc = 0, curPwrClk = 0, ifpcDelta = 0;
        if (!padReadA750HfiCore(kPadGmuRegPwrCntXo4Low, curIfpc)) {
            ifpcDelta = uint32_t(curIfpc - prevIfpc);
            prevIfpc = curIfpc;
            if (ifpcDelta) __atomic_add_fetch(&padA750IfpcCount, uint64_t(ifpcDelta), __ATOMIC_RELAXED);
        }
        if (!padReadA750HfiCore(kPadGmuRegGfxPwrClkStatus, curPwrClk))
            __atomic_store_n(&padA750GfxPwrClkStatus, curPwrClk, __ATOMIC_RELAXED);
        // Active-load IFPC suppression: hold GMU keepalive whenever the GPU is under sustained
        // 3D/compute load or high-rate 120 Hz UI animation to avoid GX power-collapse +
        // AHB fence stalls (200-400 us each), releasing back to full IFPC after 200 ms of low
        // load so loading screens (15-22% busy, <60 Hz) and idle desktop stay cool like Android.
        const bool ifpcWantPause = observed &&
            (avgPct >= 35u || percent >= 50u ||
             (sumLatches >= 4u && (avgPct >= 6u || percent >= 12u)) ||
             (now < uiAnimHoldUntil && sumLatches >= 2u) ||
             (submitWake != 0 && (level <= 2u || avgPct >= 25u || sumLatches >= 2u)));
        if (ifpcWantPause) {
            autoIfpcPause = true;
            ifpcIdleNs = 0;
        } else if (autoIfpcPause) {
            if (!observed || (sumLatches < 4u && !(now < uiAnimHoldUntil && sumLatches >= 2u) &&
                              avgPct < 22u && percent < 28u)) {
                ifpcIdleNs += ns;
                if (ifpcIdleNs >= 200000000ull) {
                    autoIfpcPause = false;
                    ifpcIdleNs = 0;
                }
            } else {
                ifpcIdleNs = 0;
            }
        }
        if (ifpcPaused && ifpcDelta == 0 && padA750GxAwake()) {
            if (ifpcSteadyTicks < 2u) ++ifpcSteadyTicks;
            if (ifpcSteadyTicks >= 2u) {
                __atomic_store_n(&padA750IfpcPaused, 1u, __ATOMIC_RELEASE);
            }
        } else {
            ifpcSteadyTicks = 0;
            __atomic_store_n(&padA750IfpcPaused, 0u, __ATOMIC_RELEASE);
        }
        // A7xx RBBM ALWAYS_COUNT counts GX cycles (slot selector zero).
        // Under IFPC, only sample while GX is actively busy and awake under keepalive,
        // and require ifpcDelta == 0 so a mid-tick GX collapse never corrupts the delta.
        auto &io = padA750GmuDevice.io;
        uint32_t selector = UINT32_MAX, cycles = 0;
        bool counted = false;
        // Under IFPC, only sample GX RBBM ALWAYS_COUNT while active-load IFPC pause has
        // steadily held keepalive across >= 2 DCVS ticks with zero collapse and GX awake.
        const bool ifpcSteadyAwake = !__atomic_load_n(&padA750IfpcActive, __ATOMIC_ACQUIRE) ||
            (__atomic_load_n(&padA750IfpcPaused, __ATOMIC_ACQUIRE) && ifpcDelta == 0 && padA750GxAwake());
        if (extended && percent >= 80 && ifpcSteadyAwake &&
            !__atomic_load_n(&padA750ResetInProgress, __ATOMIC_ACQUIRE) &&
            __atomic_load_n(&padA750GraphicsReady, __ATOMIC_ACQUIRE) && padA750Accelerator) {
            __atomic_add_fetch(&padA750DcvsInGx, 1u, __ATOMIC_SEQ_CST);
            if (!__atomic_load_n(&padA750ResetInProgress, __ATOMIC_SEQ_CST) && padA750GxAwakeRaw()) {
                counted = !io.read32(io.cookie, ShengGmuGpu, 0x507 * 4, &selector) &&
                    !selector && !io.read32(io.cookie, ShengGmuGpu, 0x31c * 4, &cycles);
            }
            __atomic_sub_fetch(&padA750DcvsInGx, 1u, __ATOMIC_RELEASE);
        }
        if (counted && haveCycles && ifpcDelta == 0 && previousLevel == level && observed && percent >= 85) {
            const unsigned mhz = uint64_t(uint32_t(cycles - previousCycles)) * 1000 / ns;
            if (mhz && mhz <= 1000) {
                __atomic_store_n(&padRbbmCyclesMHz, mhz, __ATOMIC_RELAXED);
                __atomic_store_n(&padRbbmLastLevel, level, __ATOMIC_RELAXED);
                __atomic_store_n(&padRbbmLastBusyPct, percent, __ATOMIC_RELAXED);
                if (mhz > padRbbmPeakMHz) __atomic_store_n(&padRbbmPeakMHz, mhz, __ATOMIC_RELAXED);
                __atomic_add_fetch(&padRbbmActiveSamples, 1u, __ATOMIC_RELAXED);
            }
        }
        previousCycles = cycles;
        previousLevel = level;
        haveCycles = counted;
        if (extended && __atomic_load_n(&padA750GraphicsReady, __ATOMIC_ACQUIRE) &&
            padA750Accelerator && !cooling && observed) {
            if (ceiling < padTopLevel) ceiling = padTopLevel;
            const bool wantBcl = __atomic_load_n(&opd2404_gpu_bcl, __ATOMIC_RELAXED) != 0;
            const uint32_t curBcl = __atomic_load_n(&padDcvsBcl, __ATOMIC_RELAXED);
            if (wantBcl && curBcl != 1u && curBcl != 2u) {
                // Optional GMU BCL feature control (off by default on macOS without bcl_pmic5.ko
                // to prevent unconfigured PM8550B BCL pulses from clamping GX to 209/288 MHz).
                const uint32_t command[] = {11, 1, 1};
                uint32_t header = 0, error = 0;
                const auto result = padA750HfiExchange(11, command, 3, header, error);
                const bool accepted = result == AdrenoHfiSuccess && !error;
                __atomic_store_n(&padDcvsBclError, result == AdrenoHfiSuccess ? error : uint32_t(result), __ATOMIC_RELAXED);
                __atomic_store_n(&padDcvsBcl, accepted ? 1u : 2u, __ATOMIC_RELAXED);
            } else if (!wantBcl && curBcl == 1u) {
                const uint32_t command[] = {11, 0, 0};
                uint32_t header = 0, error = 0;
                const auto result = padA750HfiExchange(11, command, 3, header, error);
                if (result == AdrenoHfiSuccess && !error) {
                    __atomic_store_n(&padDcvsBcl, 3u, __ATOMIC_RELAXED);
                }
            }
        }
        if (extended && average == 1 && !padGpuAverageBwState &&
            __atomic_load_n(&padA750GraphicsReady, __ATOMIC_ACQUIRE) && padA750Accelerator) {
            const uint32_t query[] = {122, 0};  // HFI_VALUE_GMU_AB_VOTE
            uint32_t header = 0, error = 0, capability = 0;
            const auto rc = padA750HfiExchange(12, query, 2, header, error, &capability);
            padGpuAverageBwState = rc == AdrenoHfiSuccess && !error && capability == 1 ? 2 : 1;
        }
        const uint64_t wait = __atomic_load_n(&padLastDisplayWait, __ATOMIC_RELAXED);
        uint64_t ageNs = UINT64_MAX;
        if (wait && now >= wait) absolutetime_to_nanoseconds(now - wait, &ageNs);
        uint64_t swapAgeNs = UINT64_MAX;
        if (lastSwapAbs && now >= lastSwapAbs) absolutetime_to_nanoseconds(now - lastSwapAbs, &swapAgeNs);
        // Track active display swap cadence (opd2404_direct_latches) in addition to fence waits
        // so 120 Hz UI animations with UntilFenceReady==0 (e.g. Finder Genie, WindowMove_Opaque,
        // Sheet, SmoothScroll) never lose displayBound and sawtooth down to 231-578 MHz.
        const unsigned instantPct = percent > avgPct ? percent : avgPct;
        const bool activeDisplaySwaps = (swapAgeNs <= 300000000ull) && (sumLatches >= 2u || latchDelta >= 1u);
        const bool highRateAnim = activeDisplaySwaps && (sumLatches >= 4u);
        const bool displayBound = extended && ceiling == padTopLevel && observed &&
            (avgPct >= 3 || percent >= 12 || fenceMissDelta >= 1u || beforeMissDelta >= 1u) &&
            (ageNs <= 300000000ull || activeDisplaySwaps);
        const bool gpuLoadedForBoost = (avgPct >= 42u);
        const bool uiAnimNeedsBoost = highRateAnim && (avgPct >= 6u || percent >= 10u);
        if (displayBound &&
            (((gpuLoadedForBoost || uiAnimNeedsBoost || activeDisplaySwaps) &&
              (fenceMissDelta >= 1u || over8Delta >= 1u)) ||
             (highRateAnim && beforeMissDelta >= 1u && (avgPct >= 6u || percent >= 10u)))) {
            uiAnimHoldUntil = now + uiAnimHoldAbs;
        }
        const bool uiAnimBoostActive = displayBound && (now < uiAnimHoldUntil) &&
            (avgPct >= 38u || activeDisplaySwaps);
        const unsigned lightFloor = (extended && ceiling == padTopLevel) ? 2u : 1u;
        unsigned target = level;
        if (cooling) {
            target = 1;
            quiet = 0;
        } else if ((avgPct >= 92 && sumNs >= 48000000ull) || (fullBusyNs >= 24000000ull && avgPct >= 55u)) {
            // Saturated heavy GPU load (Cyberpunk / 3DMark / Geekbench / llama): full 903 MHz
            // within 24 ms without letting 2-ms early-wake loading bursts blast to 903 MHz.
            target = ceiling;
            quiet = 0;
            stepCooldownNs = 0;
        } else if (displayBound && (fenceMissDelta >= 1u || sumFenceMiss >= 1u)) {
            // DPU missed 120 Hz VSync waiting on a GPU producer fence:
            // - For genuine 120 Hz UI animations (`highRateAnim`: >= 4 latches/64ms) even at
            //   10-25% GPU utilization (Mission Control, Genie, Settings), boost to 629-720 MHz
            //   so GPU finishes well inside the remaining post-CPU frame budget.
            // - For low-rate 20-60 FPS 3D loading screens (`!gpuLoadedForBoost && !highRateAnim`),
            //   keep the Android-like 366 MHz (lvl 3) cap to prevent thermal pre-heat.
            const bool uiHeavyAnim = highRateAnim ||
                (activeDisplaySwaps && (sumOver8 >= 1u || over8Delta >= 1u || avgPct >= 15u));
            if (!gpuLoadedForBoost && !uiHeavyAnim) {
                const unsigned lightMissCap = ceiling >= 3u ? 3u : ceiling;
                if (level < lightMissCap) {
                    __atomic_add_fetch(&padDisplayBoosts, 1u, __ATOMIC_RELAXED);
                    target = lightMissCap;
                    stepCooldownNs = 0;
                }
            } else if (!gpuLoadedForBoost && uiHeavyAnim) {
                const unsigned uiTarget = ((sumOver8 >= 1u || sumFenceMiss >= 2u) && ceiling >= 10u)
                    ? 10u
                    : (ceiling >= 8u ? 8u : ceiling);
                if (level < uiTarget) {
                    __atomic_add_fetch(&padDisplayBoosts, 1u, __ATOMIC_RELAXED);
                    target = uiTarget;
                    stepCooldownNs = 0;
                }
            } else if (fenceMissDelta >= 1u) {
                const unsigned bump = (level < 8u && ceiling >= 8u)
                    ? 8u
                    : ((sumFenceMiss >= 2u) ? ceiling : (level + 2u <= ceiling ? level + 2u : ceiling));
                if (level < bump) __atomic_add_fetch(&padDisplayBoosts, 1u, __ATOMIC_RELAXED);
                target = bump > level ? bump : level;
                stepCooldownNs = 0;
            } else if (level < 8u && ceiling >= 8u) {
                __atomic_add_fetch(&padDisplayBoosts, 1u, __ATOMIC_RELAXED);
                target = 8u;
                stepCooldownNs = 0;
            } else if (level < ceiling && stepCooldownNs >= 24000000ull && sumFenceMiss >= 2u) {
                __atomic_add_fetch(&padDisplayBoosts, 1u, __ATOMIC_RELAXED);
                target = level + 1u <= ceiling ? level + 1u : ceiling;
                stepCooldownNs = 0;
            }
            quiet = 0;
        } else if (displayBound && over8Delta >= 1u && (gpuLoadedForBoost || activeDisplaySwaps) && level < ceiling) {
            // A >8 ms GPU job just completed while display is actively animating or loaded:
            // jump to ceiling (903 MHz) on sustained >8 ms frames or >=62% busy, or 770 MHz (lvl 10)
            // on the first >8 ms 3000x2120 UI animation frame (e.g. Finder Zoom / Mission Control).
            const unsigned over8Target = (avgPct >= 62u || sumOver8 >= 2u)
                ? ceiling
                : (ceiling >= 10u ? 10u : ceiling);
            if (level < over8Target) {
                __atomic_add_fetch(&padDisplayBoosts, 1u, __ATOMIC_RELAXED);
                target = over8Target;
                stepCooldownNs = 0;
            }
            quiet = 0;
        } else if (displayBound && beforeMissDelta >= 1u &&
                   (avgPct >= 38u || (activeDisplaySwaps && (avgPct >= 8u || sumOver8 >= 1u))) &&
                   level < (sumOver8 >= 1u ? 9u : 7u) && ceiling >= 7u) {
            // CPU-side VSync miss (BeforeFenceQuery): lift GPU to 629-720 MHz so late-arriving
            // frames (e.g. AppKit window zoom steps) finish as fast as possible.
            const unsigned beforeTarget = (sumOver8 >= 1u && ceiling >= 9u) ? 9u : 7u;
            __atomic_add_fetch(&padDisplayBoosts, 1u, __ATOMIC_RELAXED);
            target = beforeTarget;
            stepCooldownNs = 0;
            quiet = 0;
        } else if (submitWake != 0 && extended && observed && level < 6u && ceiling >= 6u &&
                   (gpuLoadedForBoost || (highRateAnim && avgPct >= 8u) ||
                    (level <= 2u && temperature < 750))) {
            // Cold-start interactive burst waking from 231..299 MHz idle (level <= 2) or active
            // 120 Hz UI animation: lift directly to 578 MHz (lvl 6) within 50 us of CP_RB_WPTR
            // so Frame 1 of green-button fullscreen / Mission Control / Genie never stalls at
            // 231 MHz (eliminating >16/33 ms cold-wake spikes), while 3D loading screens sitting
            // at level 3 (366 MHz) remain untouched and idle cursor blinks drop back in 200-400 ms.
            const unsigned wakeLvl = (avgPct >= 38u || highRateAnim || level <= 2u) ? 6u : 3u;
            if (level < wakeLvl) {
                __atomic_add_fetch(&padDisplayBoosts, 1u, __ATOMIC_RELAXED);
                target = wakeLvl;
                stepCooldownNs = 0;
            }
            quiet = 0;
        } else if (displayBound && level < 6u && ceiling >= 6u && (avgPct >= 38u || (highRateAnim && avgPct >= 10u))) {
            // Cold-start 120 Hz animation burst waking from idle: step directly to efficient
            // 578 MHz (lvl 6); heavier load ramps smoothly to 680-903 MHz via busy thresholds.
            __atomic_add_fetch(&padDisplayBoosts, 1u, __ATOMIC_RELAXED);
            target = 6u;
            stepCooldownNs = 0;
            quiet = 0;
        } else if (avgPct >= 86 || (displayBound && gpuLoadedForBoost && instantPct >= 82)) {
            // Approaching frame budget: step up smoothly (+2 levels) with hysteresis.
            const uint64_t minCool = displayBound ? 24000000ull : 48000000ull;
            if (stepCooldownNs >= minCool || level <= 5u) {
                if (displayBound && level < ceiling)
                    __atomic_add_fetch(&padDisplayBoosts, 1u, __ATOMIC_RELAXED);
                target = level + 2 <= ceiling ? level + 2 : ceiling;
                stepCooldownNs = 0;
            }
            quiet = 0;
        } else if (avgPct >= 78 || (displayBound && gpuLoadedForBoost && (instantPct >= 68 ||
                                    (sumOver8 >= 2u && instantPct >= 52 && level < 6u)))) {
            // Target the 58..68% GPU efficiency sweet-spot while eliminating 231->578 MHz ramp lag
            // on bursty 120 Hz UI/Maps frames.
            if (displayBound && level < 6u && ceiling >= 6u) {
                __atomic_add_fetch(&padDisplayBoosts, 1u, __ATOMIC_RELAXED);
                target = 6u;
                stepCooldownNs = 0;
            } else {
                const uint64_t minCool = (instantPct >= 68) ? 32000000ull : 64000000ull;
                if (stepCooldownNs >= minCool || level <= 2u) {
                    if (level < ceiling)
                        __atomic_add_fetch(&padDisplayBoosts, 1u, __ATOMIC_RELAXED);
                    target = level + 1 <= ceiling ? level + 1 : ceiling;
                    stepCooldownNs = 0;
                }
            }
            quiet = 0;
        } else if (displayBound && sumOver8 >= 1u && avgPct >= 38u && level <= 6u) {
            // Hold >= 578 MHz (lvl 6) whenever display is actively waiting on >8 ms 60 FPS frames
            // so GPU never dips to 500 MHz and misses 60 Hz VSync.
            if (level < 6u && ceiling >= 6u) {
                __atomic_add_fetch(&padDisplayBoosts, 1u, __ATOMIC_RELAXED);
                target = 6u;
                stepCooldownNs = 0;
            }
            quiet = 0;
        } else if (avgPct < 3 && percent < 10 && !uiAnimBoostActive) {
            // Prompt two-stage idle drop: step down to low-voltage 422 MHz (lvl 4) after 200 ms,
            // then drop to level 1 (231 MHz) + full IFPC after 200 ms more (400 ms total idle).
            quiet += ns;
            if (level > 4u && ceiling >= 4u && quiet >= 200000000) {
                target = 4u;
                quiet = 0;
            } else if (level <= 4u && quiet >= 200000000) {
                target = 1;
                quiet = 0;
            }
        } else if (avgPct < (displayBound ? 58u : 66u)) {
            // While display is actively compositing (displayBound), keep GPU in the cool
            // 500-680 MHz efficiency band proportional to actual load rather than pinning
            // 770-903 MHz during light desktop scrolling.
            const unsigned uiFloor = uiAnimBoostActive
                ? ((avgPct >= 45u && ceiling >= 10u)
                    ? 10u
                    : ((sumOver8 >= 1u && ceiling >= 9u)
                        ? 9u
                        : ((avgPct >= 30u && ceiling >= 8u)
                            ? 8u
                            : ((sumFenceMiss >= 1u && ceiling >= 7u)
                                ? 7u
                                : (ceiling >= 6u ? 6u : ceiling)))))
                : ((highRateAnim && avgPct >= 10u && ceiling >= 6u)
                    ? 6u
                    : ((sumOver8 >= 1u && avgPct >= 38u && ceiling >= 6u)
                        ? 6u
                        : ((avgPct >= 36u && ceiling >= 5u)
                            ? 5u
                            : (((avgPct >= 24u || percent >= 40u) && ceiling >= 3u) ? 3u : lightFloor))));
            const unsigned floorLvl = displayBound ? uiFloor : 1u;
            const uint64_t downHoldNs = displayBound
                ? (uiAnimBoostActive
                    ? 180000000ull
                    : ((avgPct < 32u && level >= 6u) ? 60000000ull : ((level >= 7u) ? 180000000ull : 120000000ull)))
                : 100000000ull;
            if (level < floorLvl) {
                if (displayBound) __atomic_add_fetch(&padDisplayBoosts, 1u, __ATOMIC_RELAXED);
                target = floorLvl;
                quiet = 0;
                stepCooldownNs = 0;
            } else if (level > floorLvl) {
                quiet += ns;
                if (quiet >= downHoldNs) {
                    target = level - 1;
                    quiet = 0;
                }
            } else {
                quiet = 0;
            }
        } else {
            // Efficiency sweet-spot 66..76% (non-displayBound 66..82%): hold clock rock-solid.
            if (displayBound && level < lightFloor) {
                __atomic_add_fetch(&padDisplayBoosts, 1u, __ATOMIC_RELAXED);
                target = lightFloor;
                stepCooldownNs = 0;
            }
            quiet = 0;
        }
        // Match bound stock OPD2404 FDT thermal_zone41..48 (tj_cfg = 95.0 C, no pre-trip):
        // - Strictly honor step_wise thermalCap governed at stock 95.0 C (`padGpuTrip`).
        unsigned activeCap = ceiling;
        if (cooling) {
            cpuYieldCap = ceiling;
            cpuYieldHotNs = 0;
            cpuYieldCoolNs = 0;
            activeCap = 1u;
            __atomic_fetch_add(&padCoolingSamples, 1u, __ATOMIC_RELAXED);
        } else if (extended && observed) {
            // CPU-thermal-aware GPU yielding (within stock 903 MHz / 95 C limits):
            // Only engage once BOTH the GPU die is warm (>= 70 C) AND CPU is thermally constrained
            // (>= 92 C on d0..d3/cpuss) AND the GPU is actively running but not saturated
            // (25% <= avgPct < 75%), stepping 903 -> 834 -> 770 MHz (lvl 12..10) at 400 ms/step.
            // Immediately resets to `ceiling` on cold loads, idle/loading transitions (< 20%), or
            // >= 88%-saturated GPU workloads (3DMark/Geekbench/llama-bench).
            const unsigned cpuYieldFloor = ceiling >= 10u ? 10u : ceiling;
            if (cpuYieldCap > ceiling) cpuYieldCap = ceiling;
            int32_t maxCpuMc = 0;
            if (&opd2404_thermal_now) {
                for (unsigned ti = 0; ti < 5u; ++ti) {
                    const int32_t tmc = __atomic_load_n(&opd2404_thermal_now[ti], __ATOMIC_RELAXED);
                    if (tmc > maxCpuMc && tmc < 150000) maxCpuMc = tmc;
                }
            }
            if (temperature >= 780 && maxCpuMc >= 93500 && avgPct >= 25u && avgPct < 72u) {
                cpuYieldHotNs += ns;
                cpuYieldCoolNs = 0;
                if (cpuYieldHotNs >= 400000000ull) {
                    if (cpuYieldCap > cpuYieldFloor) --cpuYieldCap;
                    cpuYieldHotNs = 0;
                }
            } else if (maxCpuMc <= 89000 || avgPct >= 88u || avgPct < 20u || temperature <= 720) {
                cpuYieldCap = ceiling;
                cpuYieldHotNs = 0;
                cpuYieldCoolNs = 0;
            } else if (maxCpuMc <= 91000 || avgPct >= 82u || temperature <= 750) {
                cpuYieldCoolNs += ns;
                cpuYieldHotNs = 0;
                if (cpuYieldCoolNs >= 250000000ull) {
                    if (cpuYieldCap < ceiling) ++cpuYieldCap;
                    cpuYieldCoolNs = 0;
                }
            } else {
                cpuYieldHotNs = 0;
                cpuYieldCoolNs = 0;
            }
            unsigned effCap = thermalCap < ceiling ? thermalCap : ceiling;
            if (cpuYieldCap < effCap) effCap = cpuYieldCap;
            activeCap = effCap;
            if (target > effCap) {
                target = effCap;
                __atomic_fetch_add(&padWarmLimitSamples, 1u, __ATOMIC_RELAXED);
            }
        }
        if (!cooling && observed) {
            const int minLvl = __atomic_load_n(&opd2404_gpu_min_level, __ATOMIC_RELAXED);
            const int maxLvl = __atomic_load_n(&opd2404_gpu_max_level, __ATOMIC_RELAXED);
            if (maxLvl >= 1 && unsigned(maxLvl) < activeCap) activeCap = unsigned(maxLvl);
            if (minLvl >= 1 && unsigned(minLvl) <= ceiling && target < unsigned(minLvl)) target = unsigned(minLvl);
            if (maxLvl >= 1 && unsigned(maxLvl) <= ceiling && target > unsigned(maxLvl)) target = unsigned(maxLvl);
        }
        if (observed) {
            window += ns;
            residency[level] += ns;
            busyWindow += busy;
            observedNs += ns;
            gpuBusyNs += busy;
            // Publish both millisecond counters in one snapshot. Each wraps after 49 days.
            const uint64_t pair = (observedNs / 1000000 << 32) | uint32_t(gpuBusyNs / 1000000);
            __atomic_store_n(&padGpuObservedBusyMs, pair, __ATOMIC_RELAXED);
        }
        if (window >= 10000000000ull) {
            native_gpu_dcvs[4] = uint32_t(100 * busyWindow / window);
            for (unsigned i = 1; i <= padTopLevel; ++i) {
                if (4+i < sizeof(native_gpu_dcvs) / sizeof(native_gpu_dcvs[0]))
                    native_gpu_dcvs[4+i] = uint32_t(100 * residency[i] / window);
                residency[i] = 0;
            }
            window = busyWindow = 0;
        }
        if (padGpuAverageBwState == 2 && !padBusMeterState) {
            const bool ready = meter.prepare();
            if (!ready) meter.release();
            __atomic_store_n(&padBusMeterState, ready ? 1u : 2u, __ATOMIC_RELAXED);
        }
        if (padBusMeterState == 1 && !meter.sample(now)) {
            meter.release();
            __atomic_store_n(&padBusMeterState, 2u, __ATOMIC_RELAXED);
        }
        // Keep GBIF measured average-BW voting active throughout the non-cooling warm band;
        // zeroing it above resumeTemperature starved GMU AB down to 534-1518 MB/s against 16 GB/s load.
        uint32_t measured = meter.valid && observed && !cooling &&
            __atomic_load_n(&opd2404_gpu_measured_bw, __ATOMIC_RELAXED) ? meter.mbps : 0;
        if (level != target || measured != lastMeasured) {
            bool accepted = padGpuVote(target, measured);
            if (!accepted && measured) {
                __atomic_add_fetch(&padBusVoteFailures, 1u, __ATOMIC_RELAXED);
                meter.release();
                __atomic_store_n(&padBusMeterState, 3u, __ATOMIC_RELAXED);
                measured = 0;
                if (padA750HfiHealthy()) accepted = padGpuVote(target);
            }
            if (!accepted) {
                native_gpu_dcvs[3] = native_gpu_dcvs[3] + 1;
                if (!padA750HfiHealthy() || ++consecutiveVoteFails >= 8u) break;
            } else {
                consecutiveVoteFails = 0;
                if (level == target) __atomic_add_fetch(&padBusOnlyVotes, 1u, __ATOMIC_RELAXED);
                lastMeasured = measured;
                if (target > level && firstHint) {
                    __atomic_add_fetch(&padGovernorHintRaises, 1u, __ATOMIC_RELAXED);
                    if (early) __atomic_add_fetch(&padGovernorEarlyRaises, 1u, __ATOMIC_RELAXED);
                }
                level = target;
            }
        }
        // Arm early display-fence wakeup from idle/desktop clocks (<= 422 MHz, level <= 4)
        // OR whenever a recent VSync fence miss or >8 ms job occurred below ceiling so 120 Hz
        // animations wake immediately without causing an early-wake storm during steady 60 FPS gaming.
        eligible = extended && observed && !cooling && temperature < resumeTemperature &&
                   ceiling == padTopLevel && level < activeCap &&
                   (level <= 6u ||
                    fenceMissDelta >= 1u || sumFenceMiss >= 1u || over8Delta >= 1u ||
                    highRateAnim || uiAnimBoostActive ||
                    ((beforeMissDelta >= 1u || sumBeforeMiss >= 1u) &&
                     (avgPct >= 10u || percent >= 18u)));
    }
    __atomic_store_n(&padA750IfpcPaused, 0u, __ATOMIC_RELEASE);
    if (ifpcPaused) padA750KeepaliveSet(false);
    if (padA750HfiHealthy()) {
        meter.release();
        if (level > 1 || lastMeasured) (void)padGpuVote(1);
    }
    native_gpu_dcvs[0] = 0;
    __atomic_store_n(&padDcvsState, 4u, __ATOMIC_RELAXED);
}

static void padA750DcvsWorker(void *, wait_result_t)
{
    padGovernA750();
    thread_terminate(current_thread());
}

static void padStartA750Dcvs()
{
    unsigned enabled = 1;
    PE_parse_boot_argn("gpu-dcvs", &enabled, sizeof(enabled));
    if (!enabled) return;
    __atomic_store_n(&padDcvsState, 1u, __ATOMIC_RELAXED);
    thread_t thread = THREAD_NULL;
    if (kernel_thread_start(padA750DcvsWorker, nullptr, &thread) == KERN_SUCCESS) thread_deallocate(thread);
    else __atomic_store_n(&padDcvsState, 6u, __ATOMIC_RELAXED);
}
