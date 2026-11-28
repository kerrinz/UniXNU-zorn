// SPDX-License-Identifier: GPL-2.0-only
// Run the production loader and SCM encoder/continuation code on the host.
// Only raw SMC, native mapping/memory and lock boundaries are fixtures. No
// fixture is linked into the kernel or claimed as hardware behavior.
#include "../IrisFirmwareLoader26.h"
#include "ZornGen7ScmNormalGate26.h"
#include <cassert>
#include <cstdio>
#include <vector>
extern "C" size_t upstream_make_elf32(uint8_t *, int, uint32_t);

enum Fault {None, Context, Gate, Prepare, Window, Unsupported, Busy, ServiceError,
    Interrupted, Exhausted, Copy, Unsealed, Auth, Retire, Protect};
static Fault fault;
static bool gateHeld, windowSealed;
static unsigned copied, retired, released, interrupts;
static std::vector<ZornGen7SmcccArgs> frames;

bool ZornGen7ScmNormalSequence26::prepare() { return fault != Context; }
bool ZornGen7ScmNormalSequence26::heldByCurrentThread() { return gateHeld; }
bool ZornGen7ScmNormalSequence26::acquire()
{
    assert(!held_ && !gateHeld);
    if (fault == Gate) return false;
    gateHeld = true; held_ = reinterpret_cast<IORecursiveLock *>(this); return true;
}
void ZornGen7ScmNormalSequence26::release()
{ if (held_) { assert(gateHeld); gateHeld = false; held_ = nullptr; } }

IOReturn IrisPrepareFirmwareMetadata26(const IrisFirmwareImage &image,
    NativeAdrenoMemory &memory, unsigned bits, uint64_t &physical)
{
    assert(image.ready && bits == 36 && !gateHeld); physical = 0;
    if (fault == Prepare) return 101;
    assert(!memory.holdForDevice()); physical = UINT64_C(0x123400000); return 0;
}
IOReturn NativeAdrenoMemory::holdForDevice() { ++device_references_; return 0; }
IOReturn NativeAdrenoMemory::retireAfterQuiescence()
{ assert(device_references_ == 1); --device_references_; ++retired; return 0; }
IOReturn NativeAdrenoMemory::release()
{
    assert(!device_references_); ++released;
    if (fault == Retire) { quarantined_ = true; return 102; }
    return 0;
}
IOReturn IrisFirmwareWindow26::open()
{
    assert(!gateHeld && !attempted_ && !descriptor_ && !map_);
    attempted_ = true;
    opened_ = fault != Window;
    return opened_ ? 0 : 103;
}
IOReturn IrisFirmwareWindow26::copyAndSeal(const IrisFirmwareImage &image)
{
    assert(gateHeld && opened_ && !copyAttempted_ && image.ready && !frames.empty() && frames.back().x[0] == 0x42000202);
    copyAttempted_ = true;
    ++copied;
    if (fault == Copy) return 104;
    sealed_ = windowSealed = fault != Unsealed; return 0;
}

extern "C" void ZornGen7SmcccRawCall(const ZornGen7SmcccArgs *input, ZornGen7SmcccResult *out)
{
    assert(gateHeld); frames.push_back(*input); *out = {};
    const auto &a = *input;
    if (a.x[0] == 0xc2000601) {
        assert(a.x[1] == 1 && a.x[2] == 0x02000601); out->x1 = 1; return;
    }
    if (a.x[0] == 0x42000207) {
        assert(a.x[1] == 1 && a.x[2] == 9); out->x1 = fault == Unsupported ? 0 : 1; return;
    }
    if (a.x[0] == 0x42000201 || a.x[0] == 1) {
        assert(a.x[1] == 0x82 && a.x[2] == 9 && a.x[3] == UINT64_C(0x123400000));
        assert(!a.x[4] && !a.x[5] && !a.x[7]);
        if (a.x[0] == 1) assert(a.x[6] == 0x7654);
        if (fault == Busy) out->x0 = UINT64_MAX - 11;
        if (fault == ServiceError) out->x1 = 7;
        if (fault == Exhausted || (fault == Interrupted && !interrupts)) {
            ++interrupts; out->x0 = 1; out->x6 = 0x7654;
        }
        return;
    }
    if (a.x[0] == 0x42000202) {
        assert(a.x[1] == 3 && a.x[2] == 9 && a.x[3] == 0x9bb00000 && a.x[4] == 8192); return;
    }
    if (a.x[0] == 0x42000205) {
        assert(copied == 1 && windowSealed && !retired && a.x[1] == 1 && a.x[2] == 9);
        if (fault == Auth) out->x1 = 9;
        return;
    }
    if (a.x[0] == 0x42000c08) {
        assert(windowSealed && retired == 1 && released == 1);
        assert(a.x[1] == 4 && !a.x[2] && a.x[3] == 0x25800000 &&
               a.x[4] == 0x01000000 && a.x[5] == 0x24800000);
        if (fault == Protect) out->x1 = 11;
        return;
    }
    assert(false); // In particular, no PAS_SHUTDOWN/reset or error retry.
}

int main()
{
    uint8_t file[4096];
    const size_t bytes = upstream_make_elf32(file, 1, QCOM_MDT_RELOCATABLE);
    static IrisFirmwareLoader26 loaders[Protect + 1];
    for (unsigned f = None; f <= Protect; ++f) {
        fault = static_cast<Fault>(f); frames.clear();
        gateHeld = windowSealed = false; copied = retired = released = interrupts = 0;
        auto &loader = loaders[f];
        const IOReturn status = loader.load(file, bytes, 36, 2);
        const auto &o = loader.observation();
        assert(!gateHeld);
        if (fault == None || fault == Interrupted) {
            assert(!status && o.phase == IrisFirmwareLoader26::Complete && o.authenticated && o.metadataRetired);
            assert(frames.size() == (fault == None ? 6 : 7));
            assert(retired == 1 && released == 1);
        } else {
            assert(status);
            if (fault == Context || fault == Gate || fault == Prepare || fault == Window) assert(frames.empty());
            if (fault == Unsupported) assert(frames.size() == 2 && !o.metadataSubmitted && o.metadataRetired);
            if (fault == Busy || fault == ServiceError) assert(frames.size() == 3 && !copied);
            if (fault == Exhausted) {
                assert(frames.size() == 4 && interrupts == 2 && !copied);
                assert(o.call.progress == ZornGen7ScmRegisters::Progress::EntryLimitReached);
            }
            if (fault == Copy || fault == Unsealed) assert(frames.size() == 4 && !o.authenticated);
            if (fault == Auth) assert(frames.size() == 5 && !o.authenticated);
            if (fault == Retire) assert(frames.size() == 5 && o.authenticated && !o.metadataRetired && status == 102);
            if (fault == Protect) assert(frames.size() == 6 && o.authenticated && o.metadataRetired);
            if (o.metadataSubmitted && !o.authenticated) assert(!retired && !released);
        }
        const size_t calls = frames.size();
        assert(loader.load(file, bytes, 36, 2) != kIOReturnSuccess && frames.size() == calls);
    }
    puts("passed: actual PAS orchestration/register transport, interrupted continuation, failure stop/retention and successful metadata retirement");
}
