// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included inside ZornUfsCore26 after the checked APPs-aperture publication.
namespace {
ZornFt3683KernelSmmu26::Owner touchSmmuOwner363;
}

extern "C" bool zorn26_touch_apps_smmu_ready363()
{
    uintptr_t inherited = 0;
    return displayAperture338.snapshot(inherited) == ZornDisplaySmmu336::Observed && inherited;
}

extern "C" void zorn26_touch_apps_smmu_roundtrip370(uint32_t (&out)[7],
                                                    bool (*quiescent)(void *), void *cookie)
{
    namespace Route = ZornFt3683AppsSmmu;
    // status, attach, detach, bank pair, interrupt that latched a fault
    out[0] = 1;
    out[1] = out[2] = UINT32_MAX;
    out[3] = out[4] = out[6] = 0;
    enum Gate : uint32_t {
        Thread = 1, Aperture, LockMissing, LockBusy, Host, Mapping, Geometry, UfsBank, Attach, Quiescence
    };
    out[5] = Thread;
    if (!quiescent || !cookie || !preemption_enabled() || ml_at_interrupt_context() ||
        !ml_get_interrupts_enabled()) return;
    uintptr_t inherited = 0;
    out[5] = Aperture;
    if (displayAperture338.snapshot(inherited) != ZornDisplaySmmu336::Observed || !inherited) return;
    auto *const lock = gHost.lock;
    out[5] = LockMissing;
    if (!lock) return;
    out[5] = LockBusy;
    // Root I/O can already hold the transport lock when touch starts.
    // Sleep only while unlocked and never repeat an attach.
    uint64_t deadline = 0;
    clock_interval_to_deadline(250, kMillisecondScale, &deadline);
    bool held = false;
    while (mach_absolute_time() < deadline && !(held = IOLockTryLock(lock)))
        IOSleep(2);
    if (!held) return;
    // An acquire at the deadline still owns the lock. Track it explicitly.
    struct Release {
        IOLock *lock;
        ~Release() { IOLockUnlock(lock); }
    } locked{lock};
    if (mach_absolute_time() >= deadline) return;
    out[5] = Host;
    if (!gHost.ready || gHost.poisoned || gHost.smmu != inherited || gHost.cb <= inherited) return;

    // Reuse the original mapping for the UFS/display paths. The original
    // 0xd0000 window omits the end of the advertised register aperture. The
    // owner independently maps the complete vendor/ADT range with the same
    // Device attributes and holds both references during configuration.
    out[5] = Mapping;
    const auto registerRange = IODeviceMemory::withRange(0x15000000, Route::ApertureBytes);
    auto full = registerRange ? registerRange->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    if (!full) return;
    out[5] = Geometry;
    const uint32_t geometry = read32(inherited, 0x24);
    out[6] = geometry;
    const size_t cbBase = Route::PageBytes << (((geometry >> 28) & 7u) + 1);
    const auto ufsContext = gHost.cb - inherited;
    if (geometry >> 31 || cbBase * 2 != Route::ApertureBytes ||
        ufsContext < cbBase || ufsContext % Route::PageBytes) return;
    const size_t ufsBank = (ufsContext - cbBase) / Route::PageBytes;
    out[5] = UfsBank;
    if (ufsBank >= (geometry & 255u)) return;

    out[5] = Quiescence;
    if (!quiescent(cookie)) return;

    out[5] = Attach;
    out[1] = touchSmmuOwner363.attachQuiesced(full, unsigned(ufsBank), cacheCivac);
    const auto &plan = touchSmmuOwner363.plan();
    out[3] = plan.domains[0].bank | (plan.domains[1].bank << 16);
    if (out[1] == ArmSmmu4KSuccess) out[2] = touchSmmuOwner363.detachStopped();
    out[4] = touchSmmuOwner363.fault();
    if (touchSmmuOwner363.retainsHardware()) {
        out[0] = 3;
    } else if (out[1] == ArmSmmu4KSuccess && out[2] == ArmSmmu4KSuccess) {
        out[0] = 2;
    }
}
