// SPDX-License-Identifier: GPL-2.0-only
// PAS order: UniXNU-houji authenticateHeader/loadSegments, MiCode mdt_loader
// and Linux Iris iris_fw_load. Uses the already linked K80 SCM transport.
#include "IrisFirmwareLoader26.h"
#include "ZornGen7ScmNormalGate26.h"
#include "../video/board/ZornIrisResources.h"

bool IrisFirmwareLoader26::call(const ZornGen7ScmRegisters::Descriptor &descriptor,
    uint32_t budget, uint64_t expected)
{
    using namespace ZornGen7ScmRegisters;
    observation_.descriptor = descriptor;
    observation_.call = {};
    if (!ZornGen7ScmNormalSequence26::heldByCurrentThread()) return false;
    ZornGen7SmcccArgs frame{};
    const Format format{ZornGen7ScmRegisters::Convention::Arm64, CallKind::Normal};
    if (EncodeRegisterCall(&descriptor, &format, &frame) != Status::Encoded) return false;
    observation_.call = InvokeWithInterruptedContinuation(&frame, budget);
    const auto &r = observation_.call;
    return r.progress == Progress::RawReturned && r.last_return_available &&
        r.last_return.raw_returned && r.last_return.kind == ReturnKind::A0Zero &&
        r.last_return.raw.x1 == expected;
}

IOReturn IrisFirmwareLoader26::retireMetadata()
{
    /* Either no metadata address was submitted, or AUTH returned complete
     * success. MiCode's MDT loader frees this buffer after a completed load;
     * keeping it until AUTH success here avoids release on uncertain calls.
     * This is metadata lifetime only, never VPU/queue DMA quiescence. */
    if (observation_.metadataSubmitted && !observation_.authenticated) return kIOReturnBusy;
    if (metadata_.deviceReferences()) {
        const IOReturn status = metadata_.retireAfterQuiescence();
        if (status) return status;
    }
    const IOReturn status = metadata_.release();
    if (!status) observation_.metadataRetired = true;
    return status;
}

IOReturn IrisFirmwareLoader26::load(const void *file, size_t bytes, unsigned bits, uint32_t budget)
{
    using namespace ZornGen7ScmRegisters;
    if (observation_.attempted || !budget || !ZornGen7ScmNormalSequence26::prepare())
        return kIOReturnNotReady;
    observation_.attempted = true;
    observation_.phase = Prepare;
    auto finish = [&](IOReturn status) {
        observation_.status = status;
        if (!observation_.metadataSubmitted) (void)retireMetadata();
        return status;
    };
    observation_.imageStatus = iris_firmware_open(&image_, file, bytes,
        ZORN_IRIS_FIRMWARE_BASE, ZORN_IRIS_FIRMWARE_BYTES);
    if (observation_.imageStatus) return finish(kIOReturnBadArgument);
    uint64_t metadataPhysical = 0;
    IOReturn status = IrisPrepareFirmwareMetadata26(image_, metadata_, bits, metadataPhysical);
    if (status) return finish(status);
    status = window_.open();
    if (status) return finish(status);
    ZornGen7ScmNormalSequence26 sequence;
    if (!sequence.acquire()) return finish(kIOReturnNotReady);
    observation_.phase = Convention;
    observation_.convention = ZornGen7ScmConvention::Resolve(budget);
    if (observation_.convention.assessment != ZornGen7ScmConvention::Assessment::Resolved ||
        observation_.convention.convention != ZornGen7ScmRegisters::Convention::Arm64) return finish(kIOReturnUnsupported);
    observation_.phase = Support;
    if (!call({2, 7, 1, 2, {ZORN_IRIS_PAS_ID, 0, 0, 0}}, budget, 1))
        return finish(kIOReturnUnsupported);
    observation_.phase = Header;
    /* Mark before entering secure world, including a call that never returns. */
    observation_.metadataSubmitted = true;
    if (!call({2, 1, 0x82, 2, {ZORN_IRIS_PAS_ID, metadataPhysical, 0, 0}}, budget, 0))
        return finish(kIOReturnNotReady);
    if (image_.mdt.relocatable) {
        observation_.phase = Memory;
        if (!call({2, 2, 3, 2, {ZORN_IRIS_PAS_ID, image_.region_base, image_.span, 0}}, budget, 0))
            return finish(kIOReturnNotReady);
    }
    observation_.phase = Copy;
    status = window_.copyAndSeal(image_);
    if (status || !window_.sealed()) return finish(status ? status : kIOReturnNotReady);
    observation_.phase = Authenticate;
    if (!call({2, 5, 1, 2, {ZORN_IRIS_PAS_ID, 0, 0, 0}}, budget, 0))
        return finish(kIOReturnNotReady);
    observation_.authenticated = true;
    observation_.phase = RetireMetadata;
    status = retireMetadata();
    if (status) return finish(status);
    observation_.phase = ProtectVideo;
    /* MP VIDEO_VAR: four register arguments, no extended argument buffer.
     * These are the pinned SM8650/K80 CP ranges, not firmware addresses. */
    if (!call({0x0c, 8, 4, 2, {ZORN_IRIS_CP_START, ZORN_IRIS_CP_BYTES,
        ZORN_IRIS_CP_NONPIXEL_START, ZORN_IRIS_CP_NONPIXEL_BYTES}}, budget, 0))
        return finish(kIOReturnNotReady);
    observation_.phase = Complete;
    return finish(kIOReturnSuccess);
    // No automatic PAS_SHUTDOWN or reset on failure. The real board retains
    // power, queues and reservation; firmware may already be running.
}
