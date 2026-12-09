// SPDX-License-Identifier: BSD-2-Clause-Patent
extern "C" {
void zorn26_gpu_dvfs_snapshot(uint32_t out[12]);
void zorn26_host_ring_diag_snapshot(uint32_t out[12]);
void zorn26_gpu_irq_diag_snapshot(uint32_t out[8]);
int zorn26_present_cost_snapshot278(uint32_t (&out)[16]);
extern volatile uint32_t zorn_fb_coh_skips;
extern volatile uint32_t zorn_fb_active_threads;
extern volatile uint32_t zorn_direct_fence_wait[8];
extern volatile uint64_t zorn_direct_import_diag[10];
extern volatile uint32_t zorn_direct_method_stats[20][4];
extern volatile uint32_t zorn_touch_perf[8];
extern volatile uint32_t zorn_ring_stop_sub;
extern volatile uint32_t zorn_ring_handover_busy;
}

static uint64_t zorn26PerfNowUs()
{
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    return ns / 1000ULL;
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
    const int bytes = snprintf(line, cap,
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
    static uint32_t prevCoh = 0;
    static uint64_t prevSubmits = 0;
    static uint32_t prevTouchFrames = 0;
    static uint32_t prevTouchUs = 0;

    const uint64_t nowUs = zorn26PerfNowUs();
    if (nowUs < lastEmitUs + 2000000ULL) return 0;
    lastEmitUs = nowUs;

    const unsigned slot = toggle++ % 3u;
    if (slot == 2u) {
        const unsigned errBytes = zorn26FormatGpuErr(line, cap);
        if (errBytes > 0) return errBytes;
    }

    if (slot == 0u || slot == 2u) {
        uint32_t cpu[16]{};
        uint32_t gpu[12]{};
        zorn26_cpu_dvfs_snapshot(cpu);
        zorn26_gpu_dvfs_snapshot(gpu);
        const int cpuT = zorn26_tsens_cpu_deci_c();
        const int gpuT = zorn26_tsens_gpu_deci_c();
        const int bytes = snprintf(line, cap,
            "K80 DVFSDBG cT=%d.%d gT=%d.%d cst=%u c=%u/%u(%u),%u/%u(%u),%u/%u(%u),%u/%u(%u) ch=%u/%u gst=%u g=%u/%u b=%u busy=%u xo=%u gv=%u/%u/%u r=%u e=%x\r\n",
            cpuT / 10, (cpuT >= 0 ? cpuT : -cpuT) % 10,
            gpuT / 10, (gpuT >= 0 ? gpuT : -gpuT) % 10,
            cpu[0],
            cpu[2], cpu[6], cpu[10] / 10,
            cpu[3], cpu[7], cpu[11] / 10,
            cpu[4], cpu[8], cpu[12] / 10,
            cpu[5], cpu[9], cpu[13] / 10,
            cpu[14], cpu[15],
            gpu[0], gpu[1], gpu[2], gpu[4], gpu[5] / 10,
            gpu[9], gpu[6], gpu[7], gpu[8], gpu[10], gpu[11]);
        return (bytes > 0 && unsigned(bytes) < cap) ? unsigned(bytes) : 0;
    }

    uint32_t cost[16]{};
    if (!zorn26_present_cost_snapshot278(cost) || cost[0] != 278u) return 0;
    const uint32_t curCoh = __atomic_load_n(&zorn_fb_coh_skips, __ATOMIC_RELAXED);
    const uint64_t curSubmits = __atomic_load_n(&zorn_direct_submit_cost[0], __ATOMIC_RELAXED);
    const uint32_t curTouchFrames = __atomic_load_n(&zorn_touch_perf[0], __ATOMIC_RELAXED);
    const uint32_t curTouchUs = __atomic_load_n(&zorn_touch_perf[1], __ATOMIC_RELAXED);
    if (!havePrevCost) {
        memcpy(prevCost, cost, sizeof(prevCost));
        prevCoh = curCoh;
        prevSubmits = curSubmits;
        prevTouchFrames = curTouchFrames;
        prevTouchUs = curTouchUs;
        havePrevCost = true;
        return 0;
    }
    const uint32_t dtMs = cost[2] >= prevCost[2] ? (cost[2] - prevCost[2]) : 0;
    const uint32_t df = cost[1] >= prevCost[1] ? (cost[1] - prevCost[1]) : 0;
    const uint32_t dCoh = curCoh - prevCoh;
    const uint64_t dSub = curSubmits >= prevSubmits ? (curSubmits - prevSubmits) : 0;
    const uint32_t dTouchF = curTouchFrames - prevTouchFrames;
    const uint32_t dTouchUs = curTouchUs - prevTouchUs;
    const uint32_t dQ = cost[5] - prevCost[5];
    const uint32_t dBeat = cost[6] - prevCost[6];
    const uint32_t dLw = cost[7] - prevCost[7];
    const uint32_t dLc = cost[8] - prevCost[8];
    const uint32_t dAcq = cost[9] - prevCost[9];
    const uint32_t dShow = cost[10] - prevCost[10];
    memcpy(prevCost, cost, sizeof(prevCost));
    prevCoh = curCoh;
    prevSubmits = curSubmits;
    prevTouchFrames = curTouchFrames;
    prevTouchUs = curTouchUs;

    const uint32_t fps10 = dtMs ? uint32_t((uint64_t(df) * 10000ULL) / dtMs) : 0;
    const uint32_t denom = df ? df : 1u;
    const uint32_t avgSubUs = zorn_direct_submit_cost[0] ? uint32_t(zorn_direct_submit_cost[1] / zorn_direct_submit_cost[0]) : 0;
    const uint32_t avgReUs = zorn_direct_submit_cost[3] ? uint32_t(zorn_direct_submit_cost[4] / zorn_direct_submit_cost[3]) : 0;
    const uint32_t avgPubUs = zorn_direct_submit_cost[6] ? uint32_t(zorn_direct_submit_cost[7] / zorn_direct_submit_cost[6]) : 0;
    const uint32_t avgAudUs = zorn_direct_submit_cost[9] ? uint32_t(zorn_direct_submit_cost[10] / zorn_direct_submit_cost[9]) : 0;
    const uint32_t tchHz = dtMs ? uint32_t((uint64_t(dTouchF) * 1000ULL) / dtMs) : 0;
    const uint32_t tchAvgUs = dTouchF ? (dTouchUs / dTouchF) : 0;
    const uint32_t tchRet = __atomic_load_n(&zorn_touch_perf[2], __ATOMIC_RELAXED);
    const uint32_t tchMode = __atomic_load_n(&zorn_touch_perf[3], __ATOMIC_RELAXED);
    const uint32_t tchInfo = __atomic_load_n(&zorn_touch_perf[4], __ATOMIC_RELAXED);
    const uint32_t tchIrqSt = __atomic_load_n(&zorn_touch_perf[5], __ATOMIC_RELAXED);
    const uint32_t tchIrqCnt = __atomic_load_n(&zorn_touch_perf[6], __ATOMIC_RELAXED);
    const uint32_t tchSpiIrq = __atomic_load_n(&zorn_touch_perf[7], __ATOMIC_RELAXED);
    const int bytes = snprintf(line, cap,
        "K80 FPSDBG fps=%u.%u df=%u dt=%u q=%u b=%u lw=%u lc=%u acq=%u show=%u coh=%u thr=%u sub=%llu/%u(%u/%u/%u) tch=%u/%u/%u/m%u(%x)/iq%x:%u/%u\r\n",
        fps10 / 10, fps10 % 10, df, dtMs,
        dQ / denom, dBeat / denom, dLw / denom, dLc / denom, dAcq / denom, dShow / denom,
        dCoh, __atomic_load_n(&zorn_fb_active_threads, __ATOMIC_RELAXED),
        (unsigned long long)dSub, avgSubUs, avgReUs, avgPubUs, avgAudUs,
        tchHz, tchAvgUs, tchRet, tchMode, tchInfo, tchIrqSt, tchIrqCnt, tchSpiIrq);
    return (bytes > 0 && unsigned(bytes) < cap) ? unsigned(bytes) : 0;
}
