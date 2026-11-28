/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef IRIS_FIRMWARE_LOADER26_H
#define IRIS_FIRMWARE_LOADER26_H
#include "IrisFirmwareMetadata26.h"
#include "IrisFirmwareWindow26.h"
#include "ZornGen7ScmConvention.h"

/* One serialized, retained board-owner member, with immutable firmware input.
 * Before load, the actual caller must own video power/clocks, establish an
 * inactive VPU, the SMC conduit/security epoch and independent Recovery
 * watchdog. The shared normal-call gate serializes participating SCM callers;
 * it does not grant those board prerequisites. No startup caller is installed.
 * A nonreturning SMC is bounded only by the independent hardware watchdog.
 * Do not destroy this member while any uncertain resources remain. */
class IrisFirmwareLoader26 final {
public:
    enum Phase : uint32_t { Idle, Prepare, Convention, Support, Header, Memory,
        Copy, Authenticate, RetireMetadata, ProtectVideo, Complete };
    struct Observation {
        Phase phase = Idle;
        IOReturn status = kIOReturnNotReady;
        bool attempted = false, metadataSubmitted = false, authenticated = false;
        bool metadataRetired = false;
        int imageStatus = 0;
        ZornGen7ScmConvention::Result convention{};
        ZornGen7ScmRegisters::Descriptor descriptor{};
        ZornGen7ScmRegisters::CallResult call{};
    };
    IrisFirmwareLoader26() = default;
    IrisFirmwareLoader26(const IrisFirmwareLoader26 &) = delete;
    IrisFirmwareLoader26 &operator=(const IrisFirmwareLoader26 &) = delete;
    IOReturn load(const void *file, size_t fileBytes, unsigned metadataPhysicalBits,
                  uint32_t interruptedEntryBudget);
    const Observation &observation() const { return observation_; }
private:
    IrisFirmwareImage image_{};
    NativeAdrenoMemory metadata_;
    IrisFirmwareWindow26 window_;
    Observation observation_;
    bool call(const ZornGen7ScmRegisters::Descriptor &, uint32_t budget, uint64_t expected);
    IOReturn retireMetadata();
};
#endif
