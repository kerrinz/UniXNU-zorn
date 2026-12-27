// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornUiSwipe26.inc"
#include "ZornSwipeBench26.h"
#include "ZornBenchScan26.h"
#include "ZornAppWait26.h"
#include "ZornHandover26.h"
#include "ZornDrainObservation26.h"
#ifdef ZORN_SWIPE_SURFACE_AUDIT
#include "ZornSurfaceAudit26.h"
#ifdef ZORN_SCOPED_IMPORTS
#include "ZornScopedImports26.h"
#endif
#endif
extern uint32_t zorn_app_wait[ZornAppWait26::Fields * ZornAppWait26::Groups];

extern "C" uint32_t zorn_touch_epoch;
extern "C" uint32_t zorn_bench_epoch;
#include "ZornFenceWindow26.h"
extern "C" uint32_t zorn_bench_wait[ZornFenceWindow26::Fields];
extern "C" void zorn26_present_retry_us552(uint32_t (&out)[5]);
extern ZornDragTiming26 zornBenchTiming26;
#ifdef ZORN_SWIPE_PEAK_HOLD
#include "ZornPeakHold26.h"
extern "C" uint32_t zorn_peak_votes[ZornPeakHold26::Count];
#endif

namespace ZornSwipeBench26 {
static uint32_t started, physicalEpoch, produced, consumed;
constexpr unsigned Rows = Count + 6 * Rounds + 1;
static char lines[Rows][2048];

struct Snapshot {
    uint32_t scan[ZornBenchScan26::Fields];
    uint32_t waits[ZornFenceWindow26::Fields];
    uint32_t app[ZornAppWait26::Fields * ZornAppWait26::Groups];
    uint64_t shadow[ZornDrainObservation26::Groups];
    uint32_t handover[ZornHandover26::Fields];
    uint32_t cursor, cost[16], retry[5], span, busy, top;
    uint64_t submits, submitUs;
#ifdef ZORN_SWIPE_PEAK_HOLD
    uint32_t peak[ZornPeakHold26::Count];
#endif
#ifdef ZORN_SWIPE_SURFACE_AUDIT
    uint32_t surface[ZornSurfaceAudit26::Fields];
#ifdef ZORN_SCOPED_IMPORTS
    uint32_t scope[ZornScopedImports26::Kinds];
#endif
#endif
    bool valid;

    void capture()
    {
#ifdef ZORN_SWIPE_SURFACE_AUDIT
        ZornSurfaceAudit26::counters.snapshot(surface);
#ifdef ZORN_SCOPED_IMPORTS
        ZornScopedImports26::receipts.snapshot(scope);
#endif
#endif
        zornBenchScan26.snapshot(scan);
#ifdef ZORN_SWIPE_PEAK_HOLD
        for (unsigned i = 0; i < ZornPeakHold26::Count; ++i)
            peak[i] = __atomic_load_n(&zorn_peak_votes[i], __ATOMIC_RELAXED);
#endif
        zornHandover26.snapshot(handover);
        zornDrainObservation26.snapshot(shadow);
        for (unsigned i = 0; i < ZornFenceWindow26::Fields; ++i)
            waits[i] = __atomic_load_n(&zorn_bench_wait[i], __ATOMIC_RELAXED);
        for (unsigned i = 0; i < ZornAppWait26::Fields * ZornAppWait26::Groups; ++i)
            app[i] = __atomic_load_n(&zorn_app_wait[i], __ATOMIC_RELAXED);
        cursor = zornBenchTiming26.mark();
        valid = zorn26_present_cost_snapshot278(cost) && cost[0] == 278 && !cost[14];
        zorn26_present_retry_us552(retry);
        submits = __atomic_load_n(&zorn_direct_submit_cost[0], __ATOMIC_RELAXED);
        submitUs = __atomic_load_n(&zorn_direct_submit_cost[1], __ATOMIC_RELAXED);
        span = uint32_t(__atomic_load_n(&zorn_gpu_load_diag[1], __ATOMIC_RELAXED));
        busy = uint32_t(__atomic_load_n(&zorn_gpu_load_diag[3], __ATOMIC_RELAXED));
        top = uint32_t(__atomic_load_n(&zorn_gpu_load_diag[2], __ATOMIC_RELAXED));
    }
};

static void part(unsigned id, unsigned leg, unsigned ms, const Snapshot &a, const Snapshot &b,
                 ZornDragTiming26::Window w)
{
    const unsigned index = __atomic_load_n(&produced, __ATOMIC_RELAXED);
    if (index >= Rows) return;
    auto count = [&](unsigned i) { return b.waits[i] - a.waits[i]; };
    auto app = [&](unsigned i) { return b.app[i] - a.app[i]; };
    auto move = [&](unsigned i) { return b.handover[i] - a.handover[i]; };
    auto captures = [&](unsigned i) { return uint32_t(b.shadow[i] - a.shadow[i]); };
    auto lockedUs = [&](unsigned i) { return uint32_t((b.shadow[i] - a.shadow[i]) >> 32); };
#ifdef ZORN_SWIPE_SURFACE_AUDIT
    auto audit = [&](unsigned i) { return b.surface[i] - a.surface[i]; };
#endif
    const unsigned timedOut = count(2) + count(3) + count(4) + count(5) + count(6);
    // Queue, lease wall, show and retry durations are wall time. They can overlap.
    snprintf(lines[index], sizeof(lines[index]),
        "K80 SWPART id=%u leg=%u ms=%u ok=%u drag=%u/%llu/%u/%u/%u load=%u/%u/%u "
        "sub=%llu/%llu cost=%u/%u/%u/%u retry=%u/%u/%u/%u/%u wait=%u/%u/%u poll=%u/%u/%u/%u/%u/%u app=%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u move=%u/%u/%u/%u/%u/%u drain=%u/%u/%u/%u/%u/%u/%u/%u/%u/%u owner=%u/%u/%u/%u/%u/%u/%u probe=%u/%u/%u/%u irqstep=%u/%u/%u shadow=%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u window=%u/%u/%u/%u/%u"
#ifdef ZORN_SWIPE_PEAK_HOLD
        " peak=%u/%u/%u"
#endif
#ifdef ZORN_SWIPE_SURFACE_AUDIT
        " surface=%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u"
        " dpu=%u/%u/%u/%u/%u/%u/%u/%u/%u"
#ifdef ZORN_SCOPED_IMPORTS
        " scope=%u/%u/%u/%u/%u/%u/%u"
#endif
#endif
        "\r\n",
        id, leg, ms, unsigned(a.valid && b.valid && !w.lost),
        w.count, (unsigned long long)w.totalUs, w.over16, w.over33, w.maxUs,
        b.span - a.span, b.busy - a.busy, b.top - a.top,
        (unsigned long long)(b.submits - a.submits), (unsigned long long)(b.submitUs - a.submitUs),
        b.cost[1] - a.cost[1], b.cost[5] - a.cost[5], b.cost[7] - a.cost[7], b.cost[10] - a.cost[10],
        b.retry[0] - a.retry[0], b.retry[1] - a.retry[1], b.retry[2] - a.retry[2],
        b.retry[3] - a.retry[3], b.retry[4] - a.retry[4],
        count(0), count(1), timedOut, count(2), count(3), count(4), count(5), count(6), count(7),
        app(0), app(1), app(2), app(3), app(4), app(5),
        app(6), app(7), app(8), app(9), app(10), app(11),
        move(0), move(1), move(2), move(3), move(4), move(5),
        move(6), move(7), move(8), move(9), move(10),
        move(11), move(12), move(13), move(14), move(15),
        move(16), move(17), move(18), move(19), move(20), move(21), move(22),
        move(23), move(24), move(25), move(26), move(27), move(28), move(29),
        captures(0), lockedUs(0), captures(1), lockedUs(1), captures(2), lockedUs(2),
        captures(3), lockedUs(3), captures(4), lockedUs(4), captures(5), lockedUs(5),
        move(30), move(31), move(32), move(33), move(34)
#ifdef ZORN_SWIPE_PEAK_HOLD
        , b.peak[0] - a.peak[0], b.peak[1] - a.peak[1], b.peak[2] - a.peak[2]
#endif
#ifdef ZORN_SWIPE_SURFACE_AUDIT
        , audit(0), audit(1), audit(2), audit(3), audit(4), audit(5), audit(6), audit(7), audit(8), audit(9), audit(10), audit(11), audit(12)
        , audit(13), audit(14), audit(15), audit(16), audit(17), audit(18), audit(19), audit(20), audit(21)
#ifdef ZORN_SCOPED_IMPORTS
        , b.scope[0] - a.scope[0], b.scope[1] - a.scope[1], b.scope[2] - a.scope[2], b.scope[3] - a.scope[3], b.scope[4] - a.scope[4], b.scope[5] - a.scope[5], b.scope[6] - a.scope[6]
#endif
#endif
        );
    __atomic_store_n(&produced, index + 1, __ATOMIC_RELEASE);
}

static void publish(unsigned id, Result r, uint64_t startMs, unsigned cpu, unsigned gpu,
                    unsigned busy, unsigned top, unsigned span, ZornDragTiming26::Window w,
                    const Snapshot &before, const Snapshot &after)
{
    const unsigned index = __atomic_load_n(&produced, __ATOMIC_RELAXED);
    if (index >= Rows) return;
    auto diff = [&](unsigned i) { return after.scan[i] - before.scan[i]; };
    snprintf(lines[index], sizeof(lines[index]),
        "K80 SWIPE id=%u p=%u rc=%u at=%llu ms=%u n=%u late=%u raw=%x/%x temp=%u/%u load=%u/%u/%u drag=%u/%llu/%u/%llu/%u/%u/%u/%u parts=%u over8=%u scan=%u/%u/%u/%u/%u/%u/%u supply=%u/%u/%u/%u/%u retire=%u/%u/%u cp=%u/%u/%u stages=%u/%u/%u/%u/%u/%u/%u/%u/%u path=%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u layout=%u/%u/%u/%u/%u/%u/%u/%u rotate=%u/%u/%u/%u/%u/%u/%u/%u jobs=%u/%u/%u/%u/%u/%u/%u/%u direct=%u chain=%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u route=%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u clock=%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u stream=%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u/%u\r\n",
        id, unsigned(phase(id)), unsigned(r.status), (unsigned long long)startMs,
        r.ms, r.sent, r.maxLate, r.raw, r.lift, cpu, gpu, span, busy, top,
        w.count, (unsigned long long)w.totalUs, w.slowCount, (unsigned long long)w.slowUs,
        w.maxUs, w.over16, w.over33, w.lost, id && r.status == Ok ? (phase(id) >= Notification ? 2u : 1u) : 0u,
        w.over8, diff(0), diff(1), diff(2), diff(3), diff(4), diff(5), diff(6),
        diff(7), diff(8), diff(9), diff(10), diff(11), diff(12), diff(13), diff(14), diff(15), diff(16), diff(17),
        diff(18), diff(19), diff(20), diff(21), diff(22), diff(23), diff(24), diff(25), diff(26),
        diff(27), diff(28), diff(29), diff(30), diff(31), diff(32),
        diff(33), diff(34), diff(35), diff(36), diff(37),
        diff(38), diff(39), diff(40), diff(41), diff(42), diff(43), diff(44), diff(45),
        diff(46), diff(47), diff(48), diff(49), diff(50), diff(51), diff(52), diff(53),
        diff(54), diff(55), diff(56), diff(57), diff(58), diff(59), diff(60), diff(61), diff(62),
        diff(63), diff(64), diff(65), diff(66), diff(67), diff(68), diff(69),
        diff(70), diff(71), diff(72), diff(73), diff(74), diff(75), diff(76),
        diff(77), diff(78), diff(79), diff(80), diff(81), diff(82), diff(83), diff(84), diff(85), diff(86), diff(87),
        diff(88), diff(89), diff(90), diff(91), diff(92), diff(93), diff(94), diff(95), diff(96), diff(97), diff(98),
        diff(99), diff(100), diff(101), diff(102), diff(103), diff(104), diff(105), diff(106), diff(107), diff(108), diff(109),
        diff(110), diff(111), diff(112), diff(113), diff(114), diff(115), diff(116), diff(117),
        diff(118), diff(119), diff(120), diff(121), diff(122), diff(123), diff(124),
        diff(125), diff(126), diff(127), diff(128), diff(129), diff(130), diff(131),
        diff(132), diff(133), diff(134), diff(135), diff(136), diff(137));
    __atomic_store_n(&produced, index + 1, __ATOMIC_RELEASE);
}

static void fail(Status status)
{
    Result r;
    r.status = status;
    publish(0, r, 0, 0, 0, 0, 0, 0, {}, {}, {});
}

struct Backend : ZornUiSwipeBackend26 {
    unsigned cpu = 0, gpu = 0, turnMs = 0;
    Snapshot middle{};
    void turn(unsigned ms) { turnMs = ms; middle.capture(); }
    explicit Backend(ZornUiSwipeService26 &s) : ZornUiSwipeBackend26{s} {}
    Status guard()
    {
        if (__atomic_load_n(&zorn_touch_epoch, __ATOMIC_ACQUIRE) != physicalEpoch ||
            __atomic_load_n(&zorn_touch_active_contacts, __ATOMIC_RELAXED)) return Physical;
        if (!ready()) return NoClient;
        if (__atomic_load_n(&zorn_dpu_qseed_state, __ATOMIC_ACQUIRE) != 7) return Display;
        const int c = zorn26_tsens_cpu_deci_c(), g = zorn26_tsens_gpu_deci_c();
        if (!zorn26_tsens_valid_flag() || c <= 0 || g <= 0) return Heat;
        if (unsigned(c) > cpu) cpu = unsigned(c);
        if (unsigned(g) > gpu) gpu = unsigned(g);
        return c >= 950 || g >= 800 ? Heat : Ok;
    }
    void contact(bool active)
    {
        const unsigned epoch = __atomic_load_n(&zorn_bench_epoch, __ATOMIC_RELAXED);
        if ((epoch & 1) != unsigned(active))
            __atomic_store_n(&zorn_bench_epoch, epoch + 1, __ATOMIC_RELEASE);
    }
};

extern "C" int zorn26_bench_lit_points();

static int litPoints()
{
    for (unsigned attempt = 0; attempt < 20; ++attempt) {
        const int lit = zorn26_bench_lit_points();
        if (lit >= 0) return lit;
        IOSleep(2);
    }
    return -1;
}

static void finish(Backend &io, unsigned completed, Status status, uint32_t buttons)
{
    // All scoring snapshots and the final release precede this one-shot action.
    IOSleep(400);
    const int before = litPoints();
    auto allowed = [&]() {
        const bool untouched = __atomic_load_n(&zorn_touch_epoch, __ATOMIC_ACQUIRE) == physicalEpoch &&
            !__atomic_load_n(&zorn_touch_active_contacts, __ATOMIC_RELAXED);
        const bool idle = __atomic_load_n(&zorn_buttons26::gEvents, __ATOMIC_ACQUIRE) == buttons &&
            !__atomic_load_n(&zorn_buttons_last_mask, __ATOMIC_RELAXED) &&
            !__atomic_load_n(&zorn_buttons26::gFiredLatched, __ATOMIC_ACQUIRE);
        return mayLock(completed, status, before, untouched, idle,
                       __atomic_load_n(&zorn_dpu_qseed_state, __ATOMIC_ACQUIRE) == 7);
    };
    auto *buttonsHid = __atomic_load_n(&zorn_buttons26::gHid, __ATOMIC_ACQUIRE);
    const auto start = io.nowMs();
    const bool sent = buttonsHid && allowed() && buttonsHid->benchLock(allowed);
    int after = -1, late = -1;
    int copies = -1;
    if (sent) {
        IOSleep(2500);
        after = litPoints();
        Snapshot a{}, b{};
        a.capture();
        IOSleep(5000);
        b.capture();
        late = litPoints();
        if (a.valid && b.valid) copies = int(b.cost[1] - a.cost[1]);
    }
    const unsigned index = __atomic_load_n(&produced, __ATOMIC_RELAXED);
    if (index >= Rows) return;
    snprintf(lines[index], sizeof(lines[index]),
        "K80 SWLOCK at=%llu done=%u rc=%u sent=%u lit=%d/%d/%d copies5s=%d\r\n",
        (unsigned long long)start, completed, unsigned(status), unsigned(sent), before, after, late, copies);
    __atomic_store_n(&produced, index + 1, __ATOMIC_RELEASE);
}

static void run(ZornUiSwipeService26 &service)
{
    Backend io(service);
    const uint32_t buttons = __atomic_load_n(&zorn_buttons26::gEvents, __ATOMIC_ACQUIRE);
    for (unsigned poll = 0; poll < 40 && !io.ready(); ++poll) IOSleep(250);
    for (unsigned id = 0; id < Count; ++id) {
        if (id) IOSleep(id == 1 ? 5000 : 1800);
        io.cpu = io.gpu = 0;
        Snapshot before{}, after{};
        before.capture();
        const uint64_t start = io.nowMs();
        Result r = gesture(io, phase(id));
        after.capture();
        IOSleep(50);
        const auto w = zornBenchTiming26.read();
        if (r.status == Ok && id && (!w.count || w.lost)) r.status = NoFrames;
        publish(id, r, start, io.cpu, io.gpu, after.busy - before.busy,
                after.top - before.top, after.span - before.span, w, before, after);
        if (id && r.status == Ok) {
            if (phase(id) < Notification) {
                part(id, 0, r.ms, before, after, w);
            } else {
                // Keep the gap spanning the turn in the whole gesture only.
                const auto &mid = io.middle;
                const auto end = zornBenchTiming26.consumed;
                const auto down = zornBenchTiming26.range(before.cursor, mid.cursor);
                const auto up = zornBenchTiming26.range(mid.cursor + (mid.cursor != end), end);
                part(id, 0, io.turnMs, before, mid, down);
                part(id, 1, r.ms - io.turnMs, mid, after, up);
            }
        }
        if (r.status != Ok || id + 1 == Count) {
            finish(io, id + unsigned(r.status == Ok), r.status, buttons);
            break;
        }
    }
}

static void worker(void *, wait_result_t)
{
    IOSleep(18000);
    IOService *platform = IOService::getPlatform();
    auto *service = platform ? new ZornUiSwipeService26 : nullptr;
    const bool attached = service && service->init() && service->attach(platform);
    if (attached && service->start(platform)) {
        service->registerService();
        run(*service);
        service->release();
    } else {
        if (attached) service->detach(platform);
        OSSafeReleaseNULL(service);
        fail(Start);
    }
    (void)thread_terminate(current_thread());
}

// The existing CDC consumer drains immutable rows independently of FPSDBG.
static unsigned next(char *line, unsigned cap)
{
    if (!started && __atomic_load_n(&zorn_dpu_qseed_state, __ATOMIC_ACQUIRE) == 7) {
        started = 1;
        // A timed MPSS session needs the CDC consumer and GPU telemetry,
        // but synthetic swipes heat the phone and interfere with manual UI.
        int modem = 0;
        if (PE_parse_boot_argn("zorn_mpss_boot", &modem, sizeof(modem)) && modem == 1)
            return 0;
        physicalEpoch = __atomic_load_n(&zorn_touch_epoch, __ATOMIC_ACQUIRE);
        thread_t thread = THREAD_NULL;
        if (physicalEpoch & 1) fail(Physical);
        else if (kernel_thread_start(worker, nullptr, &thread) == KERN_SUCCESS && thread != THREAD_NULL)
            thread_deallocate(thread);
        else fail(Start);
    }
    if (consumed >= __atomic_load_n(&produced, __ATOMIC_ACQUIRE)) return 0;
    const unsigned bytes = unsigned(strlen(lines[consumed]));
    if (!bytes || bytes >= cap) return 0;
    memcpy(line, lines[consumed++], bytes + 1);
    return bytes;
}
}
