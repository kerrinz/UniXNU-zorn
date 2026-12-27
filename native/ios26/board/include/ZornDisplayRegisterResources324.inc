/* SPDX-License-Identifier: GPL-2.0-only */
IOReturn ZornGen7DarwinBoardOwner::setDisplayRegisterResources(bool hold)
{
    using namespace ZornGen7Rpmh;
    using namespace ZornDisplayLeaseProbe325;
    using Phase = DisplayRegisterResources324::Phase;
    if (!callable()) return kIOReturnNotReady;
    auto &s = *storage_;
    IORecursiveLockLock(s.gates.startup);
    auto finish = [&](IOReturn result) {
        IORecursiveLockUnlock(s.gates.startup);
        return result;
    };
    auto &display = s.display_register_resources;
    if (s.stage != Stage::CpuReady || !s.arc_startup || !s.arc_startup->result.source_forward_returned ||
        !s.gpu_icc_inputs_ready || !s.gpu_icc_inputs || !s.owned_global_vdd_gate ||
        !s.rsc_storage || !s.rsc_storage->forwardAllowed() || !s.rsc_cache || !s.rsc_reservation) {
        return finish(kIOReturnNotReady);
    }
    auto &steps = hold ? display.acquireSteps : display.releaseSteps;
    if ((hold && display.phase != Phase::Idle) || (!hold && display.phase != Phase::Held)) {
        return finish(kIOReturnNotReady);
    }

    // DISP_CC runtime resume names VDD_MM and VDD_MXA in this order.
    // Group 3 is the registered supplied MMCX core. Group 1 is the same MX
    // core used by the GPU and GCC. Display owns separate consumers on both.
    if (hold) {
        constexpr size_t groups[] = {3, 1};
        for (const size_t group : groups) {
            if (!s.arc_parent_devices[group] || !actualArcParentBound(group, *s.arc_parent_devices[group])) {
                return finish(kIOReturnNotReady);
            }
        }
        if (!s.owned_core_supplier_fields) return finish(kIOReturnNotReady);
        display.rails[0].core = s.upstream_arc_cores[0];
        display.rails[1].core = s.owned_arc_cores[1];
        if (!display.rails[0].core || !display.rails[1].core ||
            !display.rails[0].core->supply_ || display.rails[1].core->supply_) return finish(kIOReturnNotReady);
        auto *mmcx = s.live_supplied_proxies;
        if (!mmcx || mmcx->live_next || !mmcx->consumer.supplier ||
            mmcx->consumer.supplier->fields != &display.rails[0].core->supplier_) return finish(kIOReturnNotReady);
        display.rails[0].baseline = &mmcx->consumer.projection;
        for (auto *proxy = s.live_regulator_proxies; proxy; proxy = proxy->live_next) {
            if (proxy->consumer.supplier && proxy->consumer.supplier->fields == &s.owned_core_supplier_fields[1]) {
                if (display.rails[1].baseline) return finish(kIOReturnNotReady);
                display.rails[1].baseline = &proxy->consumer.projection;
            }
        }
    }
    auto baselineHeld = [] (const DisplayRegisterResources324::Rail &rail) {
        auto &core = *rail.core;
        IOLockLock(core.dependent_);
        const auto *member = core.consumers_;
        while (member && member != rail.baseline) member = member->next;
        const bool held = member && member->enable_count && core.use_count_ &&
            member->min_value >= 48 && member->max_value >= member->min_value;
        IOLockUnlock(core.dependent_);
        return held;
    };
    // Keep the actual native proxy floor before modifying either lease.
    // The IPC/ARC calls use separate consumers; no boot firmware vote is removed.
    if (!s.owned_core_supplier_fields || !s.regulator_proxies_returned || !s.mmcx_proxy_returned ||
        s.regulator_proxies_removed || !baselineHeld(display.rails[0]) || !baselineHeld(display.rails[1])) {
        if (!hold) display.phase = Phase::Retained;
        return finish(kIOReturnNotReady);
    }
    steps |= CheckedExistingProxies;
    if (hold) {
        const auto raw = s.gpu_icc_inputs->prepareDisplayRegisterBandwidth();
        if (raw != kIOReturnSuccess) return finish(raw);
    }
    display.phase = Phase::Transition;
    auto retainFailure = [&](IOReturn result) {
        display.phase = Phase::Retained;
        return finish(result);
    };
    if (hold) {
        for (auto &rail : display.rails) {
            auto &core = *rail.core;
            void *enable = allocate(sizeof(NativeOwnedArcEnable), alignof(NativeOwnedArcEnable));
            void *raise = allocate(sizeof(NativeOwnedArcVoltage), alignof(NativeOwnedArcVoltage));
            void *lower = allocate(sizeof(NativeOwnedArcVoltage), alignof(NativeOwnedArcVoltage));
            if (!enable || !raise || !lower) return retainFailure(kIOReturnNoMemory);
            rail.enable = ::new(enable) NativeOwnedArcEnable(core, rail.consumer,
                *s.rsc_cache, *s.rsc_reservation, s.gates.startup);
            rail.raise = ::new(raise) NativeOwnedArcVoltage(*rail.enable, *s.rsc_cache, *s.rsc_reservation);
            rail.lower = ::new(lower) NativeOwnedArcVoltage(*rail.enable, *s.rsc_cache, *s.rsc_reservation);
            for (auto *node = &core; node; node = node->supply_) {
                if (rail.disableCount == 2) return retainFailure(kIOReturnNotReady);
                auto *consumer = node == &core ? &rail.consumer : &core.supply_consumer_;
                void *memory = allocate(sizeof(UncoupledArcCoreDisable), alignof(UncoupledArcCoreDisable));
                if (!memory) return retainFailure(kIOReturnNoMemory);
                rail.disable[rail.disableCount++] = ::new(memory) UncoupledArcCoreDisable(
                    node->voltage_, node->enable_, node->disable_, consumer, node->supplier_.arc,
                    &node->supplier_.voter, *s.rsc_cache, *s.rsc_reservation, node->notifiers_);
            }
            IOLockLock(core.dependent_);
            if (core.exclusive_ || core.open_count_ == UINT32_MAX) {
                IOLockUnlock(core.dependent_);
                return retainFailure(kIOReturnNotReady);
            }
            rail.consumer.next = core.consumers_;
            core.consumers_ = &rail.consumer;
            ++core.open_count_;
            IOLockUnlock(core.dependent_);
            if (!rail.enable->prepareActualHeldStartup()) return retainFailure(kIOReturnNotReady);
        }
        steps |= PreparedConsumers;
    } else {
        // The display caller must retire its register accesses before this
        // entry. It releases the SDE bus vote before the DISP_CC rail votes.
        const auto raw = s.gpu_icc_inputs->setDisplayRegisterBandwidth(0);
        if (raw != kIOReturnSuccess) return retainFailure(raw);
        steps |= BandwidthReturned;
    }

    IORecursiveLockUnlock(s.gates.startup);
    IOLockLock(s.owned_global_vdd_gate);
    bool returned = true;
    for (auto &rail : display.rails) {
        const bool mmcx = &rail == &display.rails[0];
        if (!s.rsc_storage->forwardAllowed()) { returned = false; break; }
        // qcom_cc_runtime_resume votes level 1 (MIN_SVS = 48). The existing
        // native regulator applies the real constraints and ARC selector.
        // Normal unvote sets level 0 before the matching disable.
        auto voltage = (hold ? rail.raise : rail.lower)->setActualRange(hold ? 48 : 0, INT32_MAX);
        if (!voltage.source_return_available || voltage.source_return || !s.rsc_storage->forwardAllowed()) {
            returned = false;
            break;
        }
        steps |= mmcx ? MmcxVoltageReturned : MxVoltageReturned;
        if (hold) {
            const auto result = rail.enable->enableActual();
            returned = result.source_return_available && !result.source_return;
        } else {
            const auto result = rail.enable->disableActual(rail.disable, rail.disableCount);
            returned = result.source_return_available && !result.source_return && result.last.consumer_decremented;
        }
        if (!returned) break;
        steps |= mmcx ? MmcxReferenceReturned : MxReferenceReturned;
    }
    IOLockUnlock(s.owned_global_vdd_gate);
    IORecursiveLockLock(s.gates.startup);
    if (!returned || !s.rsc_storage->forwardAllowed()) return retainFailure(kIOReturnNotReady);

    if (hold) {
        // This is the independent SDE register path's first nonzero vector
        // (14,000 kB/s). DISP_CC itself has no interconnect edge in zorn FDT.
        const auto raw = s.gpu_icc_inputs->setDisplayRegisterBandwidth(14000);
        if (raw != kIOReturnSuccess) return retainFailure(raw);
        steps |= BandwidthReturned;
        display.phase = Phase::Held;
    } else {
        for (auto &rail : display.rails) {
            auto &core = *rail.core;
            IOLockLock(core.dependent_);
            auto **slot = &core.consumers_;
            while (*slot && *slot != &rail.consumer) slot = &(*slot)->next;
            if (!*slot || rail.consumer.enable_count || !core.open_count_) {
                IOLockUnlock(core.dependent_);
                return retainFailure(kIOReturnNotReady);
            }
            *slot = rail.consumer.next;
            rail.consumer.next = nullptr;
            --core.open_count_;
            IOLockUnlock(core.dependent_);
        }
        // The membership is retired. The board still owns these one-shot
        // request frames until their asynchronous transports permit disposal.
        steps |= RemovedConsumers;
        display.phase = Phase::Released;
    }
    return finish(kIOReturnSuccess);
}

IOReturn ZornGen7DarwinBoardOwner::probeDisplayRegisterResources325()
{
    namespace L = ZornDisplayLeaseProbe325;
    namespace R = ZornRuntimeDisplayCadence344;
    namespace H = ZornDisplayHeldTiming335;
    if (!callable()) return kIOReturnNotReady;
    uint32_t idle = 0;
    if (!__atomic_compare_exchange_n(&displayLeasePhase325, &idle, 1u, false,
            __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return kIOReturnExclusiveAccess;

    auto &record = displayLeaseWords325;
    auto &state = *storage_;
    uint64_t ns = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
    record[L::UptimeMs] = uint32_t(ns / 1000000);
    auto finish = [&](uint32_t status, IOReturn raw) {
        record[L::Status] = status;
        __atomic_store_n(&displayLeasePhase325, 2u, __ATOMIC_RELEASE);
        return raw;
    };
    if (!zorn26_read_display_gcc325(state.platform, record[L::GccBefore]))
        return finish(L::ClockUnavailable, kIOReturnIOError);

    const auto acquire = setDisplayRegisterResources(true);
    record[L::AcquireRaw] = uint32_t(acquire);
    record[L::AcquireSteps] = state.display_register_resources.acquireSteps;
    if (acquire != kIOReturnSuccess) return finish(L::AcquireFailed, acquire);
    if (!zorn26_read_display_gcc325(state.platform, record[L::GccHeld]))
        return finish(L::HeldClockUnavailable, kIOReturnIOError);

    zorn26_capture_display_clocks334(state.platform, displayClockWords334);
    zorn26_capture_held_dpu335(state.platform, displayHeldTimingWords335);
    zorn26_observe_scanout_alias345(state.platform, displayScanoutWords345);
    const auto &held = displayHeldTimingWords335;
    if (held[H::GopAddress] == 0xfc400000 && held[H::GopStride] == 5760) {
        clock_interval_to_deadline(R::OwnerWindowMs + ZornSustainedScanout400::OwnerExtensionMs,
                                   NSEC_PER_MSEC, &displayRuntimeDeadline341);
        retain();
        const auto scheduled = ZornTouchStartThread26([](void *context, wait_result_t) {
            auto *owner = static_cast<ZornGen7DarwinBoardOwner *>(context);
            auto &state = *owner->storage_;
            // This worker owns the rail references and SDE vote until the call
            // returns. Only the prearmed normal display path can hand that
            // lifetime to the active client after ordinary scanout is admitted.
            unsigned prearmed = 0, watchdog = 0;
            const bool clientMayOwn = state.display_register_resources.phase ==
                    DisplayRegisterResources324::Phase::Held &&
                PE_parse_boot_argn("zorn26_prearmed_recovery", &prearmed, sizeof(prearmed)) && prearmed == 1 &&
                PE_parse_boot_argn("zorn_wdt", &watchdog, sizeof(watchdog)) && watchdog == 1;
            zorn26_run_live_scanout348(state.platform, displayHeldTimingWords335, displayLiveTrace348,
                displayRuntimeDeadline341, clientMayOwn, displayRuntimePublication341, displayLivePhase349);
            auto &record = displayLeaseWords325;
            const auto raw = displayLiveTrace348[ZornScanoutTrace348::Retain] ? kIOReturnNotReady :
                owner->setDisplayRegisterResources(false);
            record[L::ReleaseRaw] = uint32_t(raw);
            record[L::ReleaseSteps] = state.display_register_resources.releaseSteps;
            record[L::Status] = raw != kIOReturnSuccess ? L::ReleaseFailed :
                zorn26_read_display_gcc325(state.platform, record[L::GccAfter]) ? L::Returned : L::AfterClockUnavailable;
            __atomic_store_n(&displayLeasePhase325, 2u, __ATOMIC_RELEASE);
            owner->release();
            ZornTouchExitThread26();
        }, this);
        if (scheduled == KERN_SUCCESS) return kIOReturnSuccess;
        release();
        displayLiveTrace348[ZornScanoutTrace348::Status] = ZornScanoutTrace348::PublicationClosed;
    } else {
        displayLiveTrace348[ZornScanoutTrace348::Status] = ZornScanoutTrace348::RouteUnavailable;
    }
    const auto raw = setDisplayRegisterResources(false);
    record[L::ReleaseRaw] = uint32_t(raw);
    record[L::ReleaseSteps] = state.display_register_resources.releaseSteps;
    if (raw != kIOReturnSuccess) return finish(L::ReleaseFailed, raw);
    if (!zorn26_read_display_gcc325(state.platform, record[L::GccAfter]))
        return finish(L::AfterClockUnavailable, kIOReturnIOError);
    return finish(L::Returned, kIOReturnSuccess);
}
