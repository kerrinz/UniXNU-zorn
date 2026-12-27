// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornDragTiming26.h"
extern "C" {
void zorn26_gpu_dvfs_snapshot(uint32_t (&out)[18]);
void zorn26_bus_dvfs_snapshot(uint32_t out[8]);
extern volatile uint32_t zorn_fb_wc_active;
extern volatile uint32_t zorn_dpu_qseed_state;
extern volatile uint32_t zorn_dpu_qseed_attempt, zorn_dpu_qseed_copy_diag;
extern volatile uint32_t zorn_touch_spi_diag[6];
extern uint32_t zorn_touch_motion[4];
extern uint32_t zorn_gpu_queue_corrections;
extern volatile uint64_t zorn_gpu_load_diag[4];
void zorn26_host_ring_diag_snapshot(uint32_t out[12]);
void zorn26_gpu_irq_diag_snapshot(uint32_t out[8]);
int zorn26_present_cost_snapshot278(uint32_t (&out)[16]);
void zorn26_present_wait_counts550(uint32_t (&out)[6]);
extern volatile uint32_t zorn_fb_coh_skips;
extern volatile uint32_t zorn_fb_active_threads;
extern volatile uint32_t zorn_direct_fence_wait[8];
extern volatile uint64_t zorn_direct_import_diag[10];
extern volatile uint32_t zorn_direct_method_stats[20][4];
extern volatile uint32_t zorn_touch_perf[8];
extern volatile uint32_t zorn_ring_stop_sub;
extern volatile uint32_t zorn_ring_handover_busy;
extern volatile uint32_t zorn_direct_wc_audit[6];
extern volatile uint64_t zorn_direct_submit_phases[4];
extern volatile uint32_t zorn_wf_fast_hits[4];
extern volatile uint32_t zorn_gpu_llcc_diag[8];
extern volatile uint32_t zorn_gpu_gbif_diag[6];
extern volatile uint32_t zorn_dpu_smmu_state;
extern volatile uint32_t zorn_dpu_zc_stats[8];
__attribute__((weak)) volatile uint32_t zorn_swap_diag[6] = {};   // ended, pending, presented, retired, waiting, stopped
__attribute__((weak)) volatile uint32_t zorn_vsync_diag[4] = {};  // bbCountLo, bbRunning, bbNotifyCalls, bbLastCbOn
__attribute__((weak)) volatile uint32_t zorn_surf_diag[6] = {};   // errs, lastSite, count, mb, lastAlloc, heldReclaims
__attribute__((weak)) volatile uint32_t zorn_display_power_state = 0;
__attribute__((weak)) volatile uint64_t zorn_display_power_off_ns = 0;
volatile uint32_t zorn_swapwait_stats[6] = {};
int zorn26_tsens_cpu_peak_deci_c(void);
}


static uint64_t zorn26PerfNowUs()
{
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns / 1000ULL;
}

// The client may fail before DirectClient has a chance to count a submit.
// Keep one pending record without blocking the issuer or the CDC worker.
static uint64_t zornPendingSubmitError;
extern "C" void zorn26_submit_failure(unsigned method, unsigned raw, unsigned stage)
{
    uint64_t empty = 0;
    const uint64_t value = (uint64_t(method) << 40) | (uint64_t(stage) << 32) | raw;
    __atomic_compare_exchange_n(&zornPendingSubmitError, &empty, value, false,
                                __ATOMIC_RELAXED, __ATOMIC_RELAXED);
}

static unsigned zorn26FormatGpuErr(char *line, unsigned cap)
{
    uint32_t rd[12]{};
    uint32_t id[8]{};
    zorn26_host_ring_diag_snapshot(rd);
    zorn26_gpu_irq_diag_snapshot(id);
    const uint32_t errMask = rd[1] & 0x08ffu;
    const uint32_t fwTimeouts = zorn_direct_fence_wait[1];
    const uint64_t impFails = zorn_direct_import_diag[1];
    unsigned badMethod = 99u;
    uint32_t badCount = 0;
    uint32_t badCode = 0;
    for (unsigned m = 0; m < 20u; ++m) {
        const uint32_t cnt = zorn_direct_method_stats[m][1];
        const uint32_t code = zorn_direct_method_stats[m][2];
        if (cnt > 0 && !(m == 6u && code == 0u) && !(m == 8u && code == 0xe00002c7u)) {
            badMethod = m;
            badCount = cnt;
            badCode = code;
            break;
        }
    }
    if (!errMask && !impFails && badMethod == 99u && !rd[11] && !id[0])
        return 0;
    int bytes = snprintf(line, cap,
        "K80 GPUERR stop=%u/%x/%u hb=%u flg=%x hwf=%x st=%x irq=%x f=%u/%u rp=%u/%u io=%x@%x id=%x/%u/%x@%x/%x/%x/%x fw=%u/%u imp=%llu/%llu m%u=%u(%x)\r\n",
        rd[11], __atomic_load_n(&zorn_ring_stop_sub, __ATOMIC_RELAXED), id[0],
        __atomic_load_n(&zorn_ring_handover_busy, __ATOMIC_RELAXED),
        rd[1], rd[2], rd[3], rd[4], rd[6], rd[5], rd[7], rd[8], rd[9], rd[10],
        id[1], id[2], id[3], id[4], id[5], id[6], id[7],
        zorn_direct_fence_wait[0], fwTimeouts,
        (unsigned long long)zorn_direct_import_diag[0], (unsigned long long)impFails,
        badMethod, badCount, badCode);
    return (bytes > 0 && unsigned(bytes) < cap) ? unsigned(bytes) : 0;
}

static unsigned zorn26PerfTelemetryLine(char *line, unsigned cap)
{
    static uint64_t lastEmitUs = 0;
    static unsigned toggle = 0;
    static bool havePrevCost = false;
    static uint32_t prevCost[16]{};
    static uint32_t prevPw[6]{};
    static uint32_t prevCoh = 0;
    static uint64_t prevSubCost[12]{};
    static uint64_t prevSubPhases[4]{};
    static uint32_t prevWf[4]{};
    static uint32_t prevTouchFrames = 0;
    static uint32_t prevTouchUs = 0;
    static uint64_t prevTouchAtUs = 0;

    const uint64_t nowUs = zorn26PerfNowUs();
    if (nowUs < lastEmitUs + 2000000ULL) return 0;
    lastEmitUs = nowUs;

    const auto failure = __atomic_exchange_n(&zornPendingSubmitError, 0, __ATOMIC_RELAXED);
    if (failure) {
        const int n = snprintf(line,cap,"K80 SUBMIT method=%u stage=%u rc=%x\r\n",
            unsigned(failure >> 40),unsigned(failure >> 32) & 255u,unsigned(failure));
        if (n > 0 && unsigned(n) < cap) return unsigned(n);
    }
    const unsigned slot = toggle++ % 3u;
    if (slot == 2u) {
        const unsigned errBytes = zorn26FormatGpuErr(line, cap);
        if (errBytes > 0) return errBytes;
    }

    if (slot == 0u || slot == 2u) {
        uint32_t cpu[16]{};
        uint32_t gpu[18]{};
        uint32_t bus[8]{};
        zorn26_cpu_dvfs_snapshot(cpu);
        zorn26_gpu_dvfs_snapshot(gpu);
        zorn26_bus_dvfs_snapshot(bus);
        const int cpuT = zorn26_tsens_cpu_deci_c();
        const int peakT = zorn26_tsens_cpu_peak_deci_c();
        const int gpuT = zorn26_tsens_gpu_deci_c();
        int bytes = snprintf(line, cap,
            "K80 DVFSDBG cT=%d.%d pT=%d.%d gT=%d.%d cst=%u ui=%u c=%u/%u(%u),%u/%u(%u),%u/%u(%u),%u/%u(%u) ch=%u/%u ec=%u sc=%u l3=%u/%u ddr=%u:%u(%u/%u) gst=%u g=%u/%u b=%u busy=%u xo=%u gv=%u/%u/%u r=%u e=%x llcc=%u/%u ab=%u/%u(%u:%u/%u) load=%llu/%llu/%llu/%llu idleReset=%u/%u/%u/%u/%u qfix=%u dropBusy=%u\r\n",
            cpuT / 10, (cpuT >= 0 ? cpuT : -cpuT) % 10,
            peakT / 10, (peakT >= 0 ? peakT : -peakT) % 10,
            gpuT / 10, (gpuT >= 0 ? gpuT : -gpuT) % 10,
            cpu[0], __atomic_load_n(&zorn_ui_prefer_big, __ATOMIC_RELAXED),
            cpu[2], cpu[6], cpu[10] / 10,
            cpu[3], cpu[7], cpu[11] / 10,
            cpu[4], cpu[8], cpu[12] / 10,
            cpu[5], cpu[9], cpu[13] / 10,
            cpu[14], cpu[15], __atomic_load_n(&ZornCpuDvfs26::gRenderClips, __ATOMIC_RELAXED),
            __atomic_load_n(&ZornCpuDvfs26::gStartupClips, __ATOMIC_RELAXED),
            bus[0], bus[1], bus[2], bus[3], bus[4], bus[5],
            gpu[0], gpu[1], gpu[2], gpu[4], gpu[5] / 10,
            gpu[9], gpu[6], gpu[7], gpu[8], gpu[10], gpu[11],
            zorn_gpu_llcc_diag[0], zorn_gpu_llcc_diag[1],
            __atomic_load_n(&zorn_gpu_gbif_diag[1], __ATOMIC_RELAXED),
            __atomic_load_n(&zorn_gpu_gbif_diag[2], __ATOMIC_RELAXED),
            __atomic_load_n(&zorn_gpu_gbif_diag[0], __ATOMIC_RELAXED),
            __atomic_load_n(&zorn_gpu_gbif_diag[3], __ATOMIC_RELAXED),
            __atomic_load_n(&zorn_gpu_gbif_diag[4], __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&zorn_gpu_load_diag[0], __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&zorn_gpu_load_diag[1], __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&zorn_gpu_load_diag[2], __ATOMIC_RELAXED),
            (unsigned long long)__atomic_load_n(&zorn_gpu_load_diag[3], __ATOMIC_RELAXED),
            gpu[12], gpu[13], gpu[14], gpu[15], gpu[16],
            __atomic_exchange_n(&zorn_gpu_queue_corrections, 0u, __ATOMIC_RELAXED), gpu[17]);
        return (bytes > 0 && unsigned(bytes) < cap) ? unsigned(bytes) : 0;
    }

    uint32_t cost[16]{};
    if (!zorn26_present_cost_snapshot278(cost) || cost[0] != 278u) return 0;
    uint32_t curPw[6]{};
    zorn26_present_wait_counts550(curPw);
    const uint32_t curCoh = __atomic_load_n(&zorn_fb_coh_skips, __ATOMIC_RELAXED);
    uint64_t curSubCost[12]{};
    for (unsigned i = 0; i < 12; ++i) curSubCost[i] = __atomic_load_n(&zorn_direct_submit_cost[i], __ATOMIC_RELAXED);
    uint64_t curSubPhases[4]{};
    for (unsigned i = 0; i < 4; ++i) curSubPhases[i] = __atomic_load_n(&zorn_direct_submit_phases[i], __ATOMIC_RELAXED);
    uint32_t curWf[4]{};
    for (unsigned i = 0; i < 4; ++i) curWf[i] = __atomic_load_n(&zorn_wf_fast_hits[i], __ATOMIC_RELAXED);
    const uint32_t curTouchFrames = __atomic_load_n(&zorn_touch_perf[0], __ATOMIC_RELAXED);
    const uint32_t curTouchUs = __atomic_load_n(&zorn_touch_perf[1], __ATOMIC_RELAXED);
    static uint32_t previousMotion[4]{};
    uint32_t motion[4]{};
    for (unsigned i = 0; i < 4; ++i) {
        const auto current = __atomic_load_n(&zorn_touch_motion[i], __ATOMIC_RELAXED);
        motion[i] = current - previousMotion[i];
        previousMotion[i] = current;
    }
    const auto drag = zornDragTiming26.read();
    const uint64_t touchSpanUs = nowUs > prevTouchAtUs ? nowUs - prevTouchAtUs : 0;
    prevTouchAtUs = nowUs;
    if (!havePrevCost) {
        memcpy(prevCost, cost, sizeof(prevCost));
        memcpy(prevPw, curPw, sizeof(prevPw));
        prevCoh = curCoh;
        memcpy(prevSubCost, curSubCost, sizeof(prevSubCost));
        memcpy(prevSubPhases, curSubPhases, sizeof(prevSubPhases));
        memcpy(prevWf, curWf, sizeof(prevWf));
        prevTouchFrames = curTouchFrames;
        prevTouchUs = curTouchUs;
        havePrevCost = true;
        return 0;
    }
    const uint32_t dtMs = cost[2] >= prevCost[2] ? (cost[2] - prevCost[2]) : 0;
    const uint32_t df = cost[1] >= prevCost[1] ? (cost[1] - prevCost[1]) : 0;
    const uint32_t dCoh = curCoh - prevCoh;
    const uint64_t dSub = curSubCost[0] >= prevSubCost[0] ? (curSubCost[0] - prevSubCost[0]) : 0;
    const uint64_t dSubUs = curSubCost[1] >= prevSubCost[1] ? (curSubCost[1] - prevSubCost[1]) : 0;
    const uint64_t dReCnt = curSubCost[3] >= prevSubCost[3] ? (curSubCost[3] - prevSubCost[3]) : 0;
    const uint64_t dReUs = curSubCost[4] >= prevSubCost[4] ? (curSubCost[4] - prevSubCost[4]) : 0;
    const uint64_t dPubCnt = curSubCost[6] >= prevSubCost[6] ? (curSubCost[6] - prevSubCost[6]) : 0;
    const uint64_t dPubUs = curSubCost[7] >= prevSubCost[7] ? (curSubCost[7] - prevSubCost[7]) : 0;
    const uint64_t dAudCnt = curSubCost[9] >= prevSubCost[9] ? (curSubCost[9] - prevSubCost[9]) : 0;
    const uint64_t dAudUs = curSubCost[10] >= prevSubCost[10] ? (curSubCost[10] - prevSubCost[10]) : 0;
    const uint64_t dGateUs = curSubPhases[0] >= prevSubPhases[0] ? (curSubPhases[0] - prevSubPhases[0]) : 0;
    const uint64_t dRetUs = curSubPhases[1] >= prevSubPhases[1] ? (curSubPhases[1] - prevSubPhases[1]) : 0;
    const uint64_t dRingUs = curSubPhases[2] >= prevSubPhases[2] ? (curSubPhases[2] - prevSubPhases[2]) : 0;
    const uint64_t dPhCnt = curSubPhases[3] >= prevSubPhases[3] ? (curSubPhases[3] - prevSubPhases[3]) : 0;
    const uint32_t dWfDone = curWf[0] - prevWf[0];
    const uint32_t dWfPend = curWf[1] - prevWf[1];
    const uint32_t dWfFull = curWf[2] - prevWf[2];
    const uint32_t dTouchF = curTouchFrames - prevTouchFrames;
    const uint32_t dTouchUs = curTouchUs - prevTouchUs;
    const uint32_t dQ = cost[5] - prevCost[5];
    const uint32_t dBeat = cost[6] - prevCost[6];
    const uint32_t dLw = cost[7] - prevCost[7];
    const uint32_t dLc = cost[8] - prevCost[8];
    const uint32_t dAcq = cost[9] - prevCost[9];
    const uint32_t dShow = cost[10] - prevCost[10];
    const uint32_t dPw0 = curPw[0] - prevPw[0];
    const uint32_t dPw2 = curPw[2] - prevPw[2];
    const uint32_t dPw3 = curPw[3] - prevPw[3];
    const uint32_t dPw4 = curPw[4] - prevPw[4];
    memcpy(prevCost, cost, sizeof(prevCost));
    memcpy(prevPw, curPw, sizeof(prevPw));
    prevCoh = curCoh;
    memcpy(prevSubCost, curSubCost, sizeof(prevSubCost));
    memcpy(prevSubPhases, curSubPhases, sizeof(prevSubPhases));
    memcpy(prevWf, curWf, sizeof(prevWf));
    prevTouchFrames = curTouchFrames;
    prevTouchUs = curTouchUs;

    const uint32_t fps10 = dtMs ? uint32_t((uint64_t(df) * 10000ULL) / dtMs) : 0;
    const uint32_t denom = df ? df : 1u;
    const uint32_t avgSubUs = dSub ? uint32_t(dSubUs / dSub) : 0;
    const uint32_t avgReUs = dReCnt ? uint32_t(dReUs / dReCnt) : 0;
    const uint32_t avgPubUs = dPubCnt ? uint32_t(dPubUs / dPubCnt) : 0;
    const uint32_t avgAudUs = dAudCnt ? uint32_t(dAudUs / dAudCnt) : 0;
    const uint32_t avgGateUs = dPhCnt ? uint32_t(dGateUs / dPhCnt) : 0;
    const uint32_t avgRetUs = dPhCnt ? uint32_t(dRetUs / dPhCnt) : 0;
    const uint32_t avgRingUs = dPhCnt ? uint32_t(dRingUs / dPhCnt) : 0;
    const uint32_t wcReset = __atomic_load_n(&zorn_direct_wc_audit[5], __ATOMIC_RELAXED);
    // Presentation time can stop advancing while the touch worker keeps running.
    const uint32_t tchHz = touchSpanUs ? uint32_t((uint64_t(dTouchF) * 1000000ULL) / touchSpanUs) : 0;
    const uint32_t tchAvgUs = dTouchF ? (dTouchUs / dTouchF) : 0;
    const uint32_t tchRet = __atomic_load_n(&zorn_touch_perf[2], __ATOMIC_RELAXED);
    const uint32_t tchMode = __atomic_load_n(&zorn_touch_perf[3], __ATOMIC_RELAXED);
    const uint32_t tchInfo = __atomic_load_n(&zorn_touch_perf[4], __ATOMIC_RELAXED);
    const uint32_t tchIrqSt = __atomic_load_n(&zorn_touch_perf[5], __ATOMIC_RELAXED);
    const uint32_t tchIrqCnt = __atomic_load_n(&zorn_touch_perf[6], __ATOMIC_RELAXED);
    const uint32_t admission = __atomic_load_n(&zorn_dpu_qseed_attempt, __ATOMIC_RELAXED);
    const uint32_t tchSpiIrq = __atomic_load_n(&zorn_touch_perf[7], __ATOMIC_RELAXED);
    const uint32_t zcSt = __atomic_load_n(&zorn_dpu_smmu_state, __ATOMIC_RELAXED);
    const uint32_t zcFlips = __atomic_load_n(&zorn_dpu_zc_stats[0], __ATOMIC_RELAXED);
    const uint32_t zcFb = __atomic_load_n(&zorn_dpu_zc_stats[1], __ATOMIC_RELAXED);
    const uint32_t zcMaps = __atomic_load_n(&zorn_dpu_zc_stats[2], __ATOMIC_RELAXED);
    const uint32_t zcFail = __atomic_load_n(&zorn_dpu_zc_stats[3], __ATOMIC_RELAXED);
    const uint32_t zcFsr = __atomic_load_n(&zorn_dpu_zc_stats[5], __ATOMIC_RELAXED);
    int bytes = snprintf(line, cap,
        "K80 FPSDBG fps=%u.%u df=%u dt=%u q=%u b=%u lw=%u lc=%u pw=%u/%u/%u/%u acq=%u show=%u coh=%u wc=%u qs=%u zc=%x:%u/%u/%u/%u(%x) thr=%u sub=%llu/%u(%u/%u/%u) sp=%u/%u/%u wf=%u/%u/%u wcr=%u tw=%llu tch=%u/%u/%u/m%u(%x)/iq%x:%u/%u qa=%u/%u qc=%x si=%x/%u/%u se=%x/%x/%x mv=%u/%u/%u/%u drag=%u/%llu/%u/%llu/%u/%u/%u/%u\r\n",
        fps10 / 10, fps10 % 10, df, dtMs,
        dQ / denom, dBeat / denom, dLw / denom, dLc / denom,
        dPw0, dPw2, dPw3, dPw4,
        dAcq / denom, dShow / denom,
        dCoh, __atomic_load_n(&zorn_fb_wc_active, __ATOMIC_RELAXED),
        __atomic_load_n(&zorn_dpu_qseed_state, __ATOMIC_RELAXED),
        zcSt, zcFlips, zcFb, zcMaps, zcFail, zcFsr,
        __atomic_load_n(&zorn_fb_active_threads, __ATOMIC_RELAXED),
        (unsigned long long)dSub, avgSubUs, avgReUs, avgPubUs, avgAudUs,
        avgGateUs, avgRetUs, avgRingUs, dWfDone, dWfPend, dWfFull, wcReset,
        (unsigned long long)touchSpanUs, tchHz, tchAvgUs, tchRet, tchMode, tchInfo, tchIrqSt, tchIrqCnt, tchSpiIrq,
        admission & 255u, admission >> 8, __atomic_load_n(&zorn_dpu_qseed_copy_diag, __ATOMIC_RELAXED),
        __atomic_load_n(&zorn_touch_spi_diag[0], __ATOMIC_RELAXED),
        __atomic_load_n(&zorn_touch_spi_diag[1], __ATOMIC_RELAXED),
        __atomic_load_n(&zorn_touch_spi_diag[2], __ATOMIC_RELAXED),
        __atomic_load_n(&zorn_touch_spi_diag[3], __ATOMIC_RELAXED),
        __atomic_load_n(&zorn_touch_spi_diag[4], __ATOMIC_RELAXED),
        __atomic_load_n(&zorn_touch_spi_diag[5], __ATOMIC_RELAXED),
        motion[0], motion[1], motion[2], motion[3],
        drag.count, (unsigned long long)drag.totalUs, drag.slowCount, (unsigned long long)drag.slowUs,
        drag.maxUs, drag.over16, drag.over33, drag.lost);
    if (bytes > 0 && unsigned(bytes) < cap) {
        const uint32_t swTot = __atomic_load_n(&zorn_swapwait_stats[0], __ATOMIC_RELAXED);
        if (swTot != 0u && unsigned(bytes) + 220u < cap) {
            const int extra = snprintf(line + bytes, cap - unsigned(bytes),
                "K80 SWWAIT %u/%u/%u/%u/%u:%x z4=%u sw=%u/%u/%u/%u q=%u stp=%u vs=%u/%u/%u/%u sf=%u/%u/%u/%u pwr=%u\r\n",
                swTot,
                __atomic_load_n(&zorn_swapwait_stats[1], __ATOMIC_RELAXED),
                __atomic_load_n(&zorn_swapwait_stats[2], __ATOMIC_RELAXED),
                __atomic_load_n(&zorn_swapwait_stats[3], __ATOMIC_RELAXED),
                __atomic_load_n(&zorn_swapwait_stats[4], __ATOMIC_RELAXED),
                __atomic_load_n(&zorn_swapwait_stats[5], __ATOMIC_RELAXED),
                __atomic_load_n(&zorn_dpu_zc_stats[4], __ATOMIC_RELAXED),
                __atomic_load_n(&zorn_swap_diag[0], __ATOMIC_RELAXED),
                __atomic_load_n(&zorn_swap_diag[1], __ATOMIC_RELAXED),
                __atomic_load_n(&zorn_swap_diag[2], __ATOMIC_RELAXED),
                __atomic_load_n(&zorn_swap_diag[3], __ATOMIC_RELAXED),
                __atomic_load_n(&zorn_swap_diag[4], __ATOMIC_RELAXED),
                __atomic_load_n(&zorn_swap_diag[5], __ATOMIC_RELAXED),
                __atomic_load_n(&zorn_vsync_diag[0], __ATOMIC_RELAXED),
                __atomic_load_n(&zorn_vsync_diag[1], __ATOMIC_RELAXED),
                __atomic_load_n(&zorn_vsync_diag[2], __ATOMIC_RELAXED),
                __atomic_load_n(&zorn_vsync_diag[3], __ATOMIC_RELAXED),
                __atomic_load_n(&zorn_surf_diag[0], __ATOMIC_RELAXED),
                __atomic_load_n(&zorn_surf_diag[1], __ATOMIC_RELAXED),
                __atomic_load_n(&zorn_surf_diag[2], __ATOMIC_RELAXED),
                __atomic_load_n(&zorn_surf_diag[3], __ATOMIC_RELAXED),
                __atomic_load_n(&zorn_display_power_state, __ATOMIC_RELAXED));
            if (extra > 0 && unsigned(bytes + extra) < cap)
                bytes += extra;
        }
    }
    return (bytes > 0 && unsigned(bytes) < cap) ? unsigned(bytes) : 0;
}
