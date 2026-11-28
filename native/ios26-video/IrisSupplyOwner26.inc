/* SPDX-License-Identifier: GPL-2.0-only */
// Included after the actual K80 board owner definitions. Reuses the existing
// source-derived supplied-ARC operations, including normal recursive disable.
namespace {
bool irisSupplyEdge26(IOService &consumer, const char *key, IOService &supplier)
{
    OSSharedPtr<OSObject> edge(consumer.copyProperty(key), OSNoRetain);
    OSSharedPtr<OSObject> handle(supplier.copyProperty("phandle"), OSNoRetain);
    auto *a = OSDynamicCast(OSData, edge.get()), *b = OSDynamicCast(OSData, handle.get());
    if (!a || !b || a->getLength() != 4 || b->getLength() != 4 ||
        !a->getBytesNoCopy() || !b->getBytesNoCopy()) return false;
    const auto *x = static_cast<const uint8_t *>(a->getBytesNoCopy());
    const auto *y = static_cast<const uint8_t *>(b->getBytesNoCopy());
    bool nonzero = false;
    for (unsigned i = 0; i < 4; ++i) { if (x[i] != y[i]) return false; nonzero |= x[i] != 0; }
    return nonzero;
}
bool irisSupplyDevice26(IOService &device, IOService &platform, uint32_t base, uint32_t bytes)
{
    // These are the real, retained native DT services under this platform,
    // not detached property dictionaries. Mapping/power rights are separate.
    OSSharedPtr<IORegistryEntry> parent(device.copyParentEntry(gIOServicePlane), OSNoRetain);
    OSSharedPtr<OSObject> raw(device.copyProperty("reg"), OSNoRetain);
    auto *reg = OSDynamicCast(OSData, raw.get());
    // UniXNU hardware_properties emits an absolute <QQ> pair for a root
    // resource node. These are native ADT properties, not Android FDT cells.
    if (parent.get() != &platform || !reg || reg->getLength() != 16 || !reg->getBytesNoCopy()) return false;
    const auto *b = static_cast<const uint8_t *>(reg->getBytesNoCopy());
    uint64_t actualBase = 0, actualBytes = 0;
    for (unsigned i = 0; i < 8; ++i) {
        actualBase |= uint64_t(b[i]) << (8u * i);
        actualBytes |= uint64_t(b[i + 8]) << (8u * i);
    }
    return actualBase == base && actualBytes == bytes;
}
}

IOReturn ZornGen7DarwinBoardOwner::prepareIrisSupplies26(IOService &videoCc, IOService &mvs0c, int32_t *stepOut)
{
    using namespace ZornGen7Rpmh;
    if (!callable() || IORecursiveLockHaveLock(storage_->gates.startup)) {
        if (stepOut) *stepOut = 210;
        return kIOReturnNotReady;
    }
    auto &s = *storage_; IORecursiveLockLock(s.gates.startup);
    auto finish = [&](IOReturn r) { IORecursiveLockUnlock(s.gates.startup); return r; };
    auto &iris = s.iris_supplies;
    if (s.stage != Stage::CpuReady || iris.attempted || !s.platform) {
        if (stepOut) *stepOut = 211;
        return finish(kIOReturnNotReady);
    }
    if (!s.arc_startup || !s.arc_startup->result.source_forward_returned) {
        if (stepOut) *stepOut = 212;
        return finish(kIOReturnNotReady);
    }
    if (!s.owned_global_vdd_gate || !s.rsc_storage || !s.rsc_storage->forwardAllowed() ||
        !s.rsc_cache || !s.rsc_reservation) {
        if (stepOut) *stepOut = 213;
        return finish(kIOReturnNotReady);
    }
    if (!irisSupplyDevice26(videoCc, *s.platform, 0xaaf0000, 0x10000)) {
        if (stepOut) *stepOut = 214;
        return finish(kIOReturnNotReady);
    }
    if (!irisSupplyDevice26(mvs0c, *s.platform, 0xaaf804c, 4)) {
        if (stepOut) *stepOut = 215;
        return finish(kIOReturnNotReady);
    }
    // VIDEOCC: MMCX main and MXC main. MVS0C: MXC's MMCX voter,
    // whose real chain continues through MMCX to the CX MMCX voter.
    constexpr unsigned groups[] = {3, 2, 2}, voters[] = {0, 0, 2};
    constexpr const char *keys[] = {"vdd_mm-supply", "vdd_mxc-supply", "parent-supply"};
    NativeOwnedArcCore *cores[] = {s.upstream_arc_cores[0], s.owned_arc_cores[2], s.owned_sibling_cores[2][2]};
    IOService *devices[] = {&videoCc, &videoCc, &mvs0c};
    for (unsigned i = 0; i < 3; ++i) {
        const auto g = groups[i], v = voters[i]; auto *core = cores[i];
        if (!core || core->result_.assessment != OwnedCoreAssessment::CoreFieldsPrepared) {
            if (stepOut) *stepOut = 220 + int32_t(i);
            return finish(kIOReturnNotReady);
        }
        if (!s.arc_parent_devices[g] || !actualArcParentBound(g, *s.arc_parent_devices[g])) {
            if (stepOut) *stepOut = 230 + int32_t(i);
            return finish(kIOReturnNotReady);
        }
        if (!s.arc_startup->nodes[g][v] || !s.arc_startup->devices[g][v]) {
            if (stepOut) *stepOut = 240 + int32_t(i);
            return finish(kIOReturnNotReady);
        }
        if (!irisSupplyEdge26(*devices[i], keys[i], *s.arc_startup->devices[g][v])) {
            if (stepOut) *stepOut = 250 + int32_t(i);
            return finish(kIOReturnNotReady);
        }
    }
    if (cores[0]->supply_ != s.owned_sibling_cores[0][2] || cores[1]->supply_ ||
        cores[2]->supply_ != cores[0]) {
        if (stepOut) *stepOut = 260;
        return finish(kIOReturnNotReady);
    }
    iris.attempted = true;
    auto fail = [&](IOReturn r) { iris.retained = true; return finish(r); };
    if (!retainDependency(videoCc) || !retainDependency(mvs0c)) return fail(kIOReturnNoMemory);
    iris.clock = &videoCc; iris.domain = &mvs0c;
    for (unsigned i = 0; i < 3; ++i) {
        auto &rail = iris.rails[i]; auto &core = *cores[i]; rail.core = &core;
        // All request frames are persistent and allocated before list mutation
        // or hardware issue; a partial failure cannot leave stack-backed DMA/IRQ state.
        void *enable = allocate(sizeof(NativeOwnedArcEnable), alignof(NativeOwnedArcEnable));
        if (!enable) return fail(kIOReturnNoMemory);
        rail.enable = ::new(enable) NativeOwnedArcEnable(core, rail.consumer,
            *s.rsc_cache, *s.rsc_reservation, s.gates.startup);
        if (i < 2) {
            void *raise = allocate(sizeof(NativeOwnedArcVoltage), alignof(NativeOwnedArcVoltage));
            void *lower = allocate(sizeof(NativeOwnedArcVoltage), alignof(NativeOwnedArcVoltage));
            if (!raise || !lower) return fail(kIOReturnNoMemory);
            rail.raise = ::new(raise) NativeOwnedArcVoltage(*rail.enable, *s.rsc_cache, *s.rsc_reservation);
            rail.lower = ::new(lower) NativeOwnedArcVoltage(*rail.enable, *s.rsc_cache, *s.rsc_reservation);
        }
        auto *consumer = &rail.consumer;
        for (auto *node = &core; node; node = node->supply_) {
            if (rail.depth == 3) return fail(kIOReturnNotReady);
            void *memory = allocate(sizeof(UncoupledArcCoreDisable), alignof(UncoupledArcCoreDisable));
            if (!memory) return fail(kIOReturnNoMemory);
            rail.disable[rail.depth++] = ::new(memory) UncoupledArcCoreDisable(
                node->voltage_, node->enable_, node->disable_, consumer, node->supplier_.arc,
                &node->supplier_.voter, *s.rsc_cache, *s.rsc_reservation, node->notifiers_);
            consumer = &node->supply_consumer_;
        }
        IOLockLock(core.dependent_);
        if (core.exclusive_ || core.open_count_ == UINT32_MAX || core.valid_ops_ != 9u ||
            core.n_resolved_ != core.n_coupled_) {
            IOLockUnlock(core.dependent_); return fail(kIOReturnNotReady);
        }
        rail.consumer.next = core.consumers_; core.consumers_ = &rail.consumer; ++core.open_count_;
        IOLockUnlock(core.dependent_);
        if (!rail.enable->prepareActualHeldStartup()) return fail(kIOReturnNotReady);
        rail.state = IrisSupplyStorage26::Prepared;
    }
    iris.ready = true; return finish(kIOReturnSuccess);
}

IOReturn ZornGen7DarwinBoardOwner::enableIrisSupply26(unsigned index, int32_t &sourceError)
{
    using S = IrisSupplyStorage26;
    sourceError = INT32_MIN;
    if (index >= 3) return kIOReturnBadArgument;
    if (!callable() || IORecursiveLockHaveLock(storage_->gates.startup)) return kIOReturnNotReady;
    auto &s = *storage_; IORecursiveLockLock(s.gates.startup);
    auto finish = [&](IOReturn r) { IORecursiveLockUnlock(s.gates.startup); return r; };
    auto &iris = s.iris_supplies; auto &rail = iris.rails[index];
    if (s.stage != Stage::CpuReady || !iris.ready || iris.retained || iris.busy ||
        rail.state != S::Prepared || !s.rsc_storage->forwardAllowed() ||
        (index == 1 && iris.rails[0].state != S::Enabled) ||
        (index == 2 && (iris.rails[0].state != S::Enabled || iris.rails[1].state != S::Enabled)))
        return finish(kIOReturnNotReady);
    iris.busy = true; rail.state = S::Transition;
    IORecursiveLockUnlock(s.gates.startup); IOLockLock(s.owned_global_vdd_gate);
    bool ok = s.rsc_storage->forwardAllowed();
    if (ok && rail.raise) {
        const auto raw = rail.raise->setActualRange(48, INT32_MAX);
        ok = raw.source_return_available && !raw.source_return;
        if (raw.source_return_available && raw.source_return) sourceError = raw.source_return;
    }
    if (ok && s.rsc_storage->forwardAllowed()) {
        const auto raw = rail.enable->enableActual();
        ok = raw.source_return_available && !raw.source_return;
        if (raw.source_return_available && raw.source_return) sourceError = raw.source_return;
    } else ok = false;
    ok = ok && s.rsc_storage->forwardAllowed();
    IOLockUnlock(s.owned_global_vdd_gate); IORecursiveLockLock(s.gates.startup);
    iris.busy = false; rail.state = ok ? S::Enabled : S::Retained; iris.retained |= !ok;
    return finish(ok ? kIOReturnSuccess : kIOReturnNotReady);
}

IOReturn ZornGen7DarwinBoardOwner::disableIrisSupplyAfterQuiescence26(unsigned index, int32_t &sourceError)
{
    using S = IrisSupplyStorage26;
    sourceError = INT32_MIN;
    if (index >= 3) return kIOReturnBadArgument;
    if (!callable() || IORecursiveLockHaveLock(storage_->gates.startup)) return kIOReturnNotReady;
    auto &s = *storage_; IORecursiveLockLock(s.gates.startup);
    auto finish = [&](IOReturn r) { IORecursiveLockUnlock(s.gates.startup); return r; };
    auto &iris = s.iris_supplies; auto &rail = iris.rails[index];
    if (s.stage != Stage::CpuReady || !iris.ready || iris.retained || iris.busy ||
        (index == 2 && iris.controllerOwnsParent) ||
        rail.state != S::Enabled || !s.rsc_storage->forwardAllowed() ||
        (index < 2 && iris.rails[2].state != S::Prepared && iris.rails[2].state != S::Disabled))
        return finish(kIOReturnNotReady);
    iris.busy = true; rail.state = S::Transition;
    IORecursiveLockUnlock(s.gates.startup); IOLockLock(s.owned_global_vdd_gate);
    bool ok = s.rsc_storage->forwardAllowed();
    if (ok && rail.lower) {
        const auto raw = rail.lower->setActualRange(0, INT32_MAX);
        ok = raw.source_return_available && !raw.source_return;
        if (raw.source_return_available && raw.source_return) sourceError = raw.source_return;
    }
    if (ok && s.rsc_storage->forwardAllowed()) {
        const auto raw = rail.enable->disableActual(rail.disable, rail.depth);
        ok = raw.source_return_available && !raw.source_return;
        if (raw.source_return_available && raw.source_return) sourceError = raw.source_return;
    } else ok = false;
    ok = ok && s.rsc_storage->forwardAllowed();
    IOLockUnlock(s.owned_global_vdd_gate); IORecursiveLockLock(s.gates.startup);
    iris.busy = false; rail.state = ok ? S::Disabled : S::Retained; iris.retained |= !ok;
    return finish(ok ? kIOReturnSuccess : kIOReturnNotReady);
}

IOReturn ZornGen7DarwinBoardOwner::releaseIrisSupplyConsumers26()
{
    using S = IrisSupplyStorage26;
    if (!callable() || IORecursiveLockHaveLock(storage_->gates.startup)) return kIOReturnNotReady;
    auto &s = *storage_; IORecursiveLockLock(s.gates.startup);
    auto finish = [&](IOReturn r) { IORecursiveLockUnlock(s.gates.startup); return r; };
    auto &iris = s.iris_supplies;
    if (s.stage != Stage::CpuReady || !iris.ready || iris.retained || iris.busy) return finish(kIOReturnNotReady);
    for (const auto &rail : iris.rails)
        if (rail.state != S::Prepared && rail.state != S::Disabled) return finish(kIOReturnNotReady);
    for (auto &rail : iris.rails) {
        auto &core = *rail.core; IOLockLock(core.dependent_);
        auto **slot = &core.consumers_; while (*slot && *slot != &rail.consumer) slot = &(*slot)->next;
        if (!*slot || rail.consumer.enable_count || !core.open_count_) {
            IOLockUnlock(core.dependent_); iris.retained = true; return finish(kIOReturnNotReady);
        }
        *slot = rail.consumer.next; rail.consumer.next = nullptr; --core.open_count_;
        rail.state = S::Retired; IOLockUnlock(core.dependent_);
    }
    // Normal membership/count retirement is real. Request storage remains on
    // the existing board allocation ledger, subject to its transport lifetime.
    iris.ready = false; return finish(kIOReturnSuccess);
}
