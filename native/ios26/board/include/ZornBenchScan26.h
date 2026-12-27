// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include "ZornSubmitPath26.h"

// One ordinary framebuffer writer. Borrow the existing guarded interface
// reader only inside the native scan session. No switching or register writes.
// A boundary can rescan the same buffer. It is not a latched page flip.
struct ZornBenchScan26 {
    using Read = bool (*)(void *, uint32_t &);
    void *cookie;
    Read read;
    uint32_t priorEpoch, priorScan;
    uint64_t priorUs;
    uint32_t priorFence;
    // The shared NativeRing issues increasing fences. Match exact numbers,
    // not log order or job counts. Never use this observer for synchronization.
    uint64_t submissions[64], retirements[64], completions[64];

    // Keep the first exact CP value sampled by an existing reader. A later
    // fence can cover this one, but cannot tell when this one completed.
    void observed(uint32_t fence, uint64_t us)
    {
        if (!fence) return;
        auto *slot = &completions[fence % 64];
        uint64_t prior = __atomic_load_n(slot, __ATOMIC_RELAXED);
        const uint64_t stamp = (uint64_t(fence) << 32) | uint32_t(us);
        while (uint32_t(prior >> 32) < fence && !__atomic_compare_exchange_n(
            slot, &prior, stamp, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {}
    }

    void retired(uint32_t fence, uint64_t us)
    {
        if (fence) __atomic_store_n(&retirements[fence % 64],
            (uint64_t(fence) << 32) | uint32_t(us), __ATOMIC_RELEASE);
    }

    void submitted(uint32_t fence, uint64_t us)
    {
        if (fence) __atomic_store_n(&submissions[fence % 64],
            (uint64_t(fence) << 32) | uint32_t(us), __ATOMIC_RELEASE);
    }

    enum Field { Pairs, Elapsed, Scans, Same, Adjacent, ProducerGap, Failure, Matched, BeforeFirst, Between, AfterLast, Unmatched, Pending, Retired, Unknown, ToObservation, ToRetirement, Unseen,
        SlowPairs, SlowUs, SupplyUs, AdmissionUs, HeadUs, LeaseUs, CopyUs, ClearOverlapUs, MissingPairs,
        Setup, Capture, SwapLock, Slot, Retain, UnmappedAdmission,
        BeforeSubmit, BeforeObserved, AfterObserved, NoObservation, UnmappedSupply,
        Layers, Format, Size, Tiled, Region, UnknownLayout, Full, DefaultRect,
        Outside, Immediate, Two, Three, FourToSix, NoGeneration, Wrapped, Prohibited,
        FirstJob, SameClient, OtherClient, Batch, SameSeen, OtherSeen, SameGap, OtherGap, Direct,
        NoCapture, NoCaptureThread, NoCaptureGap, NoCaptureWait, NoCaptureWorker, NoCaptureToWait, NoCaptureAfterWait,
        Captured, CapturedThread, CapturedGap, CapturedWait, CapturedWorker, CapturedToWait, CapturedAfterWait,
        UncapturedPath, CapturedPath = UncapturedPath + ZornSubmitPath26::Width,
        OtherPath = CapturedPath + ZornSubmitPath26::Width, Sent = OtherPath + ZornSubmitPath26::Width,
        SendFailed, LateUs, LatePeriod, NotifyBetween, BeforeNotify, AfterNotify, NoNotify, NoNotifyUs,
        GateSamples, SetupUs, GateUs, CheckUs, RestoreUs, SelectUs, Stream, Fields = Stream + ZornStreamTrace26::Width };
    static_assert(Layers == 38 && Outside == 46 && FirstJob == 54 && Direct == 62 && NoCapture == 63 && Captured == 70 && UncapturedPath == 77 && Sent == 110 && Stream == 125 && Fields == 138);

    // Only the presenter writes history. IDs denote allocations, not pixel
    // content or physical backing. Unknown samples still consume a position.
    uint32_t rotationEpoch, recent[6];
    void rotate(uint32_t epoch, uint32_t generation, bool wrapped, bool prohibited)
    {
        if (!(epoch & 1u)) return;
        if (epoch != rotationEpoch) {
            rotationEpoch = epoch;
            for (auto &v : recent) v = 0;
        }
        unsigned i = 0;
        while (i < 6 && recent[i] != generation) ++i;
        add(!generation ? NoGeneration : i == 6 ? Outside : i == 0 ? Immediate :
            i == 1 ? Two : i == 2 ? Three : FourToSix, 1);
        if (wrapped) add(Wrapped, 1);
        if (prohibited) add(Prohibited, 1);
        for (i = 5; i; --i) recent[i] = recent[i - 1];
        recent[0] = generation;
    }

    // Serialized by the shared ring issuer. An attach resets the submission
    // count, so a recycled object address cannot join two client lifetimes.
    // Never log this key or use it to select a VM, a fence or a resource.
    uintptr_t lastSubmitter;
    uint32_t jobEpoch, lastJob;
    uint64_t lastJobUs, lastJobThread, waitUs, waitThread;
    uint32_t captures[64];
    ZornSubmitPath26 paths;
    uint64_t stores[64];
    uint64_t lastNotify;

    // Software notifications to backboardd only. Success does not establish
    // when (or if) the recipient ran, or that a hardware scan occurred.
    void notified(bool ok, uint64_t due, uint64_t now)
    {
        if (!ok) { add(SendFailed, 1); return; }
        add(Sent, 1);
        const auto late = now > due ? now - due : 0;
        add(LateUs, uint32_t(late));
        if (late >= 8334) add(LatePeriod, 1);
        uint64_t prior = __atomic_load_n(&lastNotify, __ATOMIC_RELAXED);
        while (prior < now && !__atomic_compare_exchange_n(
            &lastNotify, &prior, now, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {}
    }

    // Refine two disjoint r340 groups. Never count time before the same
    // anchor, including an early submit that slept before obtaining appSerial.
    void clocks(Field first, const ZornSubmitPath26::Stamp &p, uint64_t anchor,
                uint64_t end, uint64_t store)
    {
        if (!p.entry || p.entry > p.request || p.request > p.locked ||
            p.locked > p.dispatch || p.dispatch > end || end - p.entry > 2100000) return;
        if (first == CapturedPath) {
            const uint32_t age = uint32_t(end) - uint32_t(store);
            if (!lastJob || uint32_t(store >> 32) != lastJob || age > 2100000 ||
                age > end || end - age > p.entry) return;
            const auto start = end - age > anchor ? end - age : anchor;
            const auto stop = p.entry > start ? p.entry : start;
            if (p.notify > start && p.notify <= p.entry) {
                add(NotifyBetween, 1);
                add(BeforeNotify, uint32_t(p.notify - start));
                add(AfterNotify, uint32_t(stop - p.notify));
            } else {
                add(NoNotify, 1);
                add(NoNotifyUs, uint32_t(stop - start));
            }
        } else if (first == OtherPath && p.locked <= p.gateRequest &&
                   p.gateRequest <= p.gateHeld && p.gateHeld <= p.selecting &&
                   p.selecting <= p.restored && p.restored <= p.dispatch) {
            auto clip = [&](uint64_t t) { return t > anchor ? uint32_t(t - anchor) : 0u; };
            add(GateSamples, 1);
            add(SetupUs, clip(p.gateRequest) - clip(p.locked));
            add(GateUs, clip(p.gateHeld) - clip(p.gateRequest));
            add(CheckUs, clip(p.selecting) - clip(p.gateHeld));
            add(RestoreUs, clip(p.restored) - clip(p.selecting));
            add(SelectUs, clip(p.dispatch) - clip(p.restored));
            p.stream.split(anchor, p.selecting, p.restored, p.dispatch,
                [&](unsigned field, uint32_t value) { add(Field(Stream + field), value); });
        }
    }

    // One presenter, sample after the last store barrier, before releasing
    // the display read lease. Repeated swaps keep the earliest observation.
    void stored(uint32_t fence, uint64_t us)
    {
        auto *slot = &stores[fence % 64];
        if (fence && uint32_t(__atomic_load_n(slot, __ATOMIC_RELAXED) >> 32) < fence)
            __atomic_store_n(slot, (uint64_t(fence) << 32) | uint32_t(us), __ATOMIC_RELEASE);
    }

    void path(Field first, uint64_t tid, uint64_t anchor, uint64_t end, uint32_t seen)
    {
        const auto stamp = __atomic_load_n(&stores[lastJob % 64], __ATOMIC_ACQUIRE);
        const auto *p = paths.find(tid);
        if (p) clocks(first, *p, anchor, end, stamp);
        ZornSubmitPath26::split(p, anchor, end, seen, lastJob, stamp,
            [&](unsigned offset, uint32_t us) { add(Field(first + offset), us); });
    }

    // A swap can also read the copy lease without issuer. The ring never
    // reuses a fence. A delayed observer cannot replace a newer slot.
    void captured(uint32_t fence)
    {
        if (!fence) return;
        auto *slot = &captures[fence % 64];
        uint32_t old = __atomic_load_n(slot, __ATOMIC_RELAXED);
        while (old < fence && !__atomic_compare_exchange_n(
            slot, &old, fence, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {}
    }

    // Like job(), serialized by issuer. Record only the first successful
    // fast WaitFence for this exact job and owner, including successful polls.
    // This is a timestamp before unlock, not the return to userspace.
    void waitOk(uint32_t fence, uintptr_t key, uint64_t us, uint64_t tid)
    {
        if (key && key == lastSubmitter && fence && fence == lastJob &&
            !waitUs && tid && us >= lastJobUs) {
            waitUs = us;
            waitThread = tid;
        }
    }

    void job(uint32_t epoch, uint32_t fence, uint64_t us, uintptr_t key, bool fresh, unsigned ibs,
             uint64_t tid = 0)
    {
        if (!(epoch & 1u)) return;
        if (ibs > 1) add(Batch, 1);
        if (!key || !lastSubmitter || epoch != jobEpoch || !lastJob || fence <= lastJob ||
            fence - lastJob != 1 || us < lastJobUs || us - lastJobUs > 2100000) {
            add(FirstJob, 1);
        } else {
            const bool same = !fresh && key == lastSubmitter;
            add(same ? SameClient : OtherClient, 1);
            const auto cp = __atomic_load_n(&completions[lastJob % 64], __ATOMIC_ACQUIRE);
            const uint32_t seen = uint32_t(cp) - uint32_t(lastJobUs);
            if (uint32_t(cp >> 32) == lastJob && seen <= us - lastJobUs) {
                add(same ? SameSeen : OtherSeen, 1);
                const uint32_t gap = uint32_t(us - lastJobUs) - seen;
                add(same ? SameGap : OtherGap, gap);
                if (same) {
                    const bool taken = __atomic_load_n(&captures[lastJob % 64], __ATOMIC_ACQUIRE) == lastJob;
                    add(taken ? Captured : NoCapture, 1);
                    add(taken ? CapturedGap : NoCaptureGap, gap);
                    if (tid && tid == lastJobThread) add(taken ? CapturedThread : NoCaptureThread, 1);
                    if (waitUs && waitUs >= lastJobUs + seen && waitUs <= us) {
                        add(taken ? CapturedWait : NoCaptureWait, 1);
                        if (tid == waitThread) add(taken ? CapturedWorker : NoCaptureWorker, 1);
                        add(taken ? CapturedToWait : NoCaptureToWait, uint32_t(waitUs - lastJobUs) - seen);
                        add(taken ? CapturedAfterWait : NoCaptureAfterWait, uint32_t(us - waitUs));
                        path(taken ? CapturedPath : UncapturedPath, tid, waitUs, us, seen);
                    }
                } else {
                    path(OtherPath, tid, lastJobUs + seen, us, seen);
                }
            }
        }
        lastSubmitter = key;
        jobEpoch = epoch;
        lastJob = fence;
        lastJobUs = us;
        lastJobThread = tid;
        waitUs = waitThread = 0;
    }

    // Read only retained metadata. This deliberately does not prepare pages,
    // resolve physical addresses, or authorize scanout.
    template<class Surface>
    static Field layout(Surface *s, bool other, const int32_t (&src)[4], const int32_t (&dst)[4],
                        uint32_t width, uint32_t height)
    {
        if (other || !s) return Layers;
        const auto &i = s->info;
        if (i.pixelFormat != 0x42475241u || i.bytesPerElement != 4 || i.planeCount ||
            i.elementWidth != 1 || i.elementHeight != 1) return Format;
        if (i.width != width || i.height != height || i.bytesPerRow < uint64_t(width) * 4 ||
            i.bytesPerRow > 0xffff || i.bytesPerRow % 4) return Size;
        if (s->kbase && s->shared()->tiled) return Tiled;
        const auto full = [&](const int32_t *r) {
            return !r[0] && !r[1] && ((!r[2] && !r[3]) ||
                (r[2] == int32_t(width) && r[3] == int32_t(height)));
        };
        if (!full(src) || !full(dst)) return Region;
        if (!s->kbase || !s->kpixels) return UnknownLayout;
        return src[2] && dst[2] ? Full : DefaultRect;
    }
    uint32_t totals[Fields];

    void bind(void *context, Read reader)
    {
        cookie = context;
        read = reader;
        priorEpoch = 0;
    }

    void add(Field f, uint32_t value) { __atomic_fetch_add(&totals[f], value, __ATOMIC_RELAXED); }
    void snapshot(uint32_t (&out)[Fields]) const
    {
        for (unsigned i = 0; i < Fields; ++i) out[i] = __atomic_load_n(&totals[i], __ATOMIC_RELAXED);
    }

    // Partition each adjacent submission interval by the previous job's
    // observed retirement. This includes software completion processing.
    // A missing timestamp does not establish GPU activity or idleness.
    void classify(uint32_t first, uint32_t last, uint32_t start, uint32_t end)
    {
        uint32_t pending = 0, retiredUs = 0, cursor = start;
        uint32_t before = 0, after = 0;
        for (uint32_t k = first; k < last; ++k) {
            const auto next = __atomic_load_n(&submissions[(k + 1) % 64], __ATOMIC_ACQUIRE);
            const auto done = __atomic_load_n(&retirements[k % 64], __ATOMIC_ACQUIRE);
            const uint32_t stop = uint32_t(next) - uint32_t(priorUs);
            if (uint32_t(next >> 32) != k + 1 || stop < cursor || stop > end ||
                (k + 1 == last && stop != end)) {
                add(Unknown, end - start);
                return;
            }
            const uint32_t at = uint32_t(done) - uint32_t(priorUs);
            if (uint32_t(done >> 32) == k && at >= cursor && at <= 2100000) {
                const uint32_t boundary = at < stop ? at : stop;
                const auto sample = __atomic_load_n(&completions[k % 64], __ATOMIC_ACQUIRE);
                const uint32_t seen = uint32_t(sample) - uint32_t(priorUs);
                if (uint32_t(sample >> 32) == k && seen >= cursor && seen <= at) {
                    const uint32_t cut = seen < boundary ? seen : boundary;
                    before += cut - cursor;
                    after += boundary - cut;
                }
                pending += boundary - cursor;
                retiredUs += stop - boundary;
            }
            cursor = stop;
        }
        add(Pending, pending);
        add(ToObservation, before);
        add(ToRetirement, after);
        add(Unseen, pending - before - after);
        add(Retired, retiredUs);
        add(Unknown, end - start - pending - retiredUs);
    }

    void split(uint32_t fence, uint64_t queuedUs)
    {
        const uint32_t gap = uint32_t(queuedUs - priorUs);
        if (priorFence && fence > priorFence && fence - priorFence <= 64) {
            const uint32_t first = priorFence + 1;
            const auto a = __atomic_load_n(&submissions[first % 64], __ATOMIC_ACQUIRE);
            const auto b = __atomic_load_n(&submissions[fence % 64], __ATOMIC_ACQUIRE);
            // Unsigned differences tolerate microsecond wrap. Keep only
            // fully enclosed spans. Overlap and stale slots stay unassigned.
            const uint32_t start = uint32_t(a) - uint32_t(priorUs);
            const uint32_t end = uint32_t(b) - uint32_t(priorUs);
            if (uint32_t(a >> 32) == first && uint32_t(b >> 32) == fence && start <= end && end <= gap) {
                add(Matched, 1);
                add(BeforeFirst, start);
                add(Between, end - start);
                if (end > start) classify(first, fence, start, end);
                add(AfterLast, gap - end);
                return;
            }
        }
        add(Unmatched, gap);
    }

    // Sole presenter writer. The previous frame may still be releasing
    // references while a successor is submitted. Count each microsecond
    // once. ClearOverlapUs is a subset of HeadUs, never an extra stage.
    uint64_t clearStartUs, clearEndUs;
    // Copied by value under fSwapLock with the actual queue head. Its
    // original slot may be reused by the time the CPU copy is complete.
    struct Admission { uint64_t begin, captured, locked, available; };
    Admission picked;

    void admission(uint64_t entry, uint64_t admitted)
    {
        const auto clip = [&](uint64_t t) { return t < priorUs ? priorUs : t; };
        const auto &p = picked;
        if (entry > p.begin || p.begin > p.captured || p.captured > p.locked ||
            p.locked > p.available || p.available > admitted) {
            add(UnmappedAdmission, uint32_t(clip(admitted) - clip(entry)));
            return;
        }
        add(Setup, uint32_t(clip(p.begin) - clip(entry)));
        add(Capture, uint32_t(clip(p.captured) - clip(p.begin)));
        add(SwapLock, uint32_t(clip(p.locked) - clip(p.captured)));
        add(Slot, uint32_t(clip(p.available) - clip(p.locked)));
        add(Retain, uint32_t(clip(admitted) - clip(p.available)));
    }

    // Partition the positive gap up to present entry by the most recent
    // submission since the previous producer. A job may already be in
    // flight at the previous copy, or arrive during capture. Clip both.
    // Missing exact CP observations remain unknown, never assumed busy.
    void supply(uint32_t fence, uint32_t gap)
    {
        if (!gap) return;
        if (!priorFence || fence <= priorFence || fence - priorFence > 64) {
            add(UnmappedSupply, gap);
            return;
        }
        uint32_t before = 0, after = 0, unseen = 0, end = gap;
        int32_t limit = 2100000;
        for (uint32_t k = fence; k > priorFence; --k) {
            const auto job = __atomic_load_n(&submissions[k % 64], __ATOMIC_ACQUIRE);
            const int32_t at = int32_t(uint32_t(job) - uint32_t(priorUs));
            if (uint32_t(job >> 32) != k || at < -2100000 || at > limit) {
                add(UnmappedSupply, gap);
                return;
            }
            limit = at;
            if (at >= int32_t(end)) continue;
            const uint32_t start = at < 0 ? 0 : uint32_t(at);
            const auto cp = __atomic_load_n(&completions[k % 64], __ATOMIC_ACQUIRE);
            const int32_t seen = int32_t(uint32_t(cp) - uint32_t(priorUs));
            if (uint32_t(cp >> 32) != k || seen < at || seen > 2100000) {
                unseen += end - start;
            } else {
                const uint32_t cut = seen <= int32_t(start) ? start :
                                     seen >= int32_t(end) ? end : uint32_t(seen);
                before += cut - start;
                after += end - cut;
            }
            end = start;
            if (!end) break;
        }
        add(BeforeSubmit, end);
        add(BeforeObserved, before);
        add(AfterObserved, after);
        add(NoObservation, unseen);
    }
    void slow(uint64_t entry, uint64_t admitted, uint64_t selected, uint64_t readable, uint64_t now, uint32_t fence)
    {
        if (!entry || entry > admitted || admitted > selected || selected < priorUs ||
            selected > readable || readable > now) {
            add(MissingPairs, 1);
            return;
        }
        const uint64_t request = entry < priorUs ? priorUs : entry;
        const uint64_t queued = admitted < priorUs ? priorUs : admitted;
        admission(entry, admitted);
        supply(fence, uint32_t(request - priorUs));
        add(SlowPairs, 1);
        add(SlowUs, uint32_t(now - priorUs));
        add(SupplyUs, uint32_t(request - priorUs));
        add(AdmissionUs, uint32_t(queued - request));
        add(HeadUs, uint32_t(selected - queued));
        add(LeaseUs, uint32_t(readable - selected));
        add(CopyUs, uint32_t(now - readable));
        const uint64_t start = clearStartUs > queued ? clearStartUs : queued;
        const uint64_t stop = clearEndUs < selected ? clearEndUs : selected;
        if (stop > start) add(ClearOverlapUs, uint32_t(stop - start));
    }

    void copy(uint32_t epoch, bool ready, uint64_t queuedUs, uint64_t nowUs, uint32_t fence = 0,
              uint64_t admitted = 0, uint64_t selected = 0, uint64_t readable = 0)
    {
        if (!(epoch & 1u)) return;
        uint32_t scan = 0;
        if (!read || !ready || !read(cookie, scan)) {
            add(Failure, 1);
            bind(nullptr, nullptr);
            return;
        }
        if (priorEpoch == epoch) {
            const uint32_t delta = scan - priorScan;
            const uint64_t elapsed = nowUs - priorUs;
            // A gesture lasts at most two seconds. Allow one boundary at
            // either endpoint and reject counter resets or timestamp jumps.
            if (!elapsed || elapsed > 2100000 || delta > elapsed * 130 / 1000000 + 2 ||
                !queuedUs || queuedUs > nowUs) {
                add(Failure, 1);
            } else {
                if (elapsed > 33333) slow(queuedUs, admitted, selected, readable, nowUs, fence);
                add(Pairs, 1);
                add(Elapsed, uint32_t(elapsed));
                add(Scans, delta);
                add(Same, delta == 0);
                add(Adjacent, delta == 1);
                if (queuedUs > priorUs) {
                    add(ProducerGap, uint32_t(queuedUs - priorUs));
                    split(fence, queuedUs);
                }
            }
        }
        priorFence = fence;
        priorEpoch = epoch;
        priorScan = scan;
        priorUs = nowUs;
    }
};
extern ZornBenchScan26 zornBenchScan26;
