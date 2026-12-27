// SPDX-License-Identifier: BSD-2-Clause-Patent
// Uses the mechanically extracted native read core and its actual shared
// producer state; no replacement provider, mapped address or success stub.
#include "ZornHfsRoot26.h"
#include "ZornHfsImage26.h"
#include "ZornRootReadOverlay447.h"
#include "ZornRootWindow26.h"
#include "ZornRootReadPages447.inc"
#include "ZornVerifiedRootRead26.inc"
#include "ZornPlatformRecordIo26.h"
#include "ZornPlatformRecordIdentity26.h"
#include "HoujiTerminal26.h"
#include <pexpert/pexpert.h>

namespace {
uint32_t zornRootOverlayStage447;
}
extern "C" uint32_t zorn26_root_overlay_stage447()
{
    return __atomic_load_n(&zornRootOverlayStage447, __ATOMIC_ACQUIRE);
}

extern "C" dev_t mdevlookup(int); // actual bsd/dev/memdev.c definition
OSDefineMetaClassAndStructors(ZornHfsRoot26, OSObject);

IOReturn ZornHfsRoot26::create(OSObject &actualOwner, ZornHfsRoot26 *&output) {
    if (output) return kIOReturnBadArgument;
    auto *root = new ZornHfsRoot26;
    if (!root) return kIOReturnNoMemory;
    if (!root->init()) { root->release(); return kIOReturnError; }
    root->gate_ = IOLockAlloc();
    output = root; // retain actual partial construction on failure
    if (!root->gate_) return kIOReturnNoMemory;
    root->retain(); // context survives partial publication and every callback
    actualOwner.retain();
    root->owner_ = &actualOwner;
    root->status_.phase = Phase::Created;
    return kIOReturnSuccess;
}

bool ZornHfsRoot26::transportHealthy() {
    // Actual owner freezes this transport object's lifetime. Root gate -> host
    // gate is the sole new lock order; never hold host gate over publication.
    if (!gHost.lock) return false;
    IOLockLock(gHost.lock);
    const bool ready = gHost.ready && !gHost.poisoned && gHost.virt && gHost.dma;
    IOLockUnlock(gHost.lock);
    return ready;
}

ZornHfsRoot26::Status ZornHfsRoot26::bind(int index, uint64_t start, uint64_t bytes) {
    if (!gate_ || !owner_) return readStatus();
    IOLockLock(gate_);
    if (status_.attempted) {
        const Status result = status_; IOLockUnlock(gate_); return result;
    }
    status_.attempted = true;
    // Actual pinned memdev.c has16 slots. Explicit occupied/out-of-range IDs
    // panic there, so reject before publishing; the owner excludes competing
    // publication throughout. No automatic index/default selection.
    const uint64_t first = start >> 12;
    if (!ZornHfsImage26::window(index, start, bytes) ||
        index != ZornRootWindow26::MdevIndex || start != ZornRootWindow26::AbsoluteByteStart ||
        bytes != ZornRootWindow26::Bytes) {
        status_.phase = Phase::RejectedInput;
        IOLockUnlock(gate_); return readStatus();
    }
    status_.slotDevice = mdevlookup(index);
    status_.slotLookupReturned = true;
    if (status_.slotDevice != static_cast<dev_t>(-1)) {
        status_.phase = Phase::SlotUnavailable;
        IOLockUnlock(gate_); return readStatus();
    }
    if (!transportHealthy()) {
        status_.phase = Phase::TransportUnavailable;
        IOLockUnlock(gate_); return readStatus();
    }
    start_ = start; bytes_ = bytes;
    status_.phase = Phase::BounceAllocation;
    bounce_ = static_cast<uint8_t *>(IOMalloc(ZornVerifiedRootRead26::GroupBytes));
    if (!bounce_) { IOLockUnlock(gate_); return readStatus(); }
    status_.phase = Phase::HeaderRead;
    const IOReturn raw = ZornUfsCore26::read4k(0, first, 1, bounce_);
    status_.headerReadStatus = raw;
    status_.headerReadReturned = true;
    if (raw != kIOReturnSuccess) {
        failed_ = true; IOLockUnlock(gate_); return readStatus();
    }
    status_.headerMatched = ZornHfsImage26::header(bounce_, 4096);
    if (!status_.headerMatched) {
        status_.phase = Phase::HeaderRejected;
        failed_ = true; IOLockUnlock(gate_); return readStatus();
    }
    const auto readPage = [this, first](uint32_t block, uint8_t *scratch) {
        const auto result = ZornUfsCore26::read4k(0, first + block, 1, scratch);
        status_.lastDataReadReturned = true;
        status_.lastDataReadStatus = result;
        return result == kIOReturnSuccess;
    };
    if (!ZornRootReadOverlay447::CompiledPages.verify(readPage, bounce_)) {
        __atomic_store_n(&zornRootOverlayStage447, 3u, __ATOMIC_RELEASE);
        IOLog("K80 root RAM overlay preimage or read failed; refusing mdev publication\n");
        status_.phase = Phase::HeaderRejected;
        failed_ = true; IOLockUnlock(gate_); return readStatus();
    }
    __atomic_store_n(&zornRootOverlayStage447, 1u, __ATOMIC_RELEASE);
    // Explicit bounded root trial only. Actual HFSX header was read and
    // matched above;no mdev or filesystem publication has occurred yet.
    int recordRoot = 0;
    if (PE_parse_boot_argn("zorn26_root_record", &recordRoot, sizeof(recordRoot)) && recordRoot == 1) {
        Hjt26Reason milestone = {};
        hjt26_capture(&milestone, "K80 IOS26 root attach reached; actual UFS HFSX header matched; mdev publication not yet attempted; GPU not started", kZornPlatformRecordTrial);
        ZornUfsCore26::PlatformRecordObservation observation;
        const IOReturn recordRaw = ZornUfsCore26::persistPlatformRecordOnce(milestone.record, observation);
        IOLog("K80 root header milestone: raw=%08x write-returned=%u readback-returned=%u match=%u\n", recordRaw,
              observation.writeReturned, observation.readbackReturned, observation.readbackMatched);
        if (recordRaw != kIOReturnSuccess) {
            // Existing failed-transport admission:keep owner/bounce/partial
            // state pinned,and do not publish a readable root after failure.
            failed_ = true;status_.phase = Phase::TransportUnavailable;
            IOLockUnlock(gate_);return readStatus();
        }
    }
    if (!openVerifiedRootRead(bytes_, bounce_)) {
        status_.phase = Phase::HeaderRejected;
        failed_ = true;
        IOLockUnlock(gate_); return readStatus();
    }
    status_.phase = Phase::Publishing;
    // Callbacks can become reachable before mdevadd_ops returns. The real
    // owner, context, complete window and bounce storage are already pinned.
    ioAdmitted_ = true;
    IOLockUnlock(gate_);
    static const struct mdev_ops ops = {transfer, synchronize};
    const dev_t device = mdevadd_ops(index, bytes, &ops, this);
    IOLockLock(gate_);
    status_.registrationReturned = true;
    status_.device = device;
    if (device == static_cast<dev_t>(-1)) {
        ioAdmitted_ = false; failed_ = true;
        status_.phase = Phase::RegistrationRefused;
    } else if (!failed_) {
        status_.phase = Phase::Registered;
        __atomic_store_n(&signedRootOwner, this, __ATOMIC_RELEASE);
    }
    IOLockUnlock(gate_);
    return readStatus();
}

int ZornHfsRoot26::transfer(void *context, uint64_t offset, void *buffer,
                          size_t bytes, int write) {
    if (write) return EROFS; // including zero-byte writes, before any transport
    if (!context || (!buffer && bytes)) return EINVAL;
    auto *root = static_cast<ZornHfsRoot26 *>(context);
    if (!root->gate_) return ENXIO;
    IOLockLock(root->gate_);
    if (offset > root->bytes_ || bytes > root->bytes_ - offset) {
        IOLockUnlock(root->gate_); return EINVAL;
    }
    if (!root->ioAdmitted_ || root->failed_ || !transportHealthy()) {
        IOLockUnlock(root->gate_); return ENXIO;
    }
    auto *out = static_cast<uint8_t *>(buffer);
    const auto read = [root](uint64_t first, size_t blocks, uint8_t *out) {
        const auto raw = ZornUfsCore26::read4k(0, (root->start_ >> 12) + first,
            static_cast<uint32_t>(blocks), out);
        root->status_.lastDataReadStatus = raw;
        root->status_.lastDataReadReturned = true;
        return raw == kIOReturnSuccess;
    };
    const auto overlay = [](uint64_t block, const uint8_t *original) {
        auto *page = ZornRootReadOverlay447::CompiledPages.select(block, original);
        if (page && page != original)
            __atomic_store_n(&zornRootOverlayStage447, 2u, __ATOMIC_RELEASE);
        return page;
    };
    while (bytes) {
        constexpr auto blockBytes = ZornVerifiedRootRead26::BlockBytes;
        const auto *page = verifiedRootGroups.page(offset / blockBytes, read, overlay, rootSha256);
        if (!page) {
            __atomic_store_n(&zornRootOverlayStage447, 3u, __ATOMIC_RELEASE);
            root->failed_ = true;
            root->ioAdmitted_ = false;
            root->status_.phase = Phase::ReadFailure;
            IOLockUnlock(root->gate_); return EIO;
        }
        const size_t skip = offset % blockBytes;
        const size_t room = blockBytes - skip;
        const size_t take = bytes < room ? bytes : room;
        memcpy(out, page + skip, take);
        out += take; offset += take; bytes -= take;
    }
    IOLockUnlock(root->gate_);
    return 0;
}

int ZornHfsRoot26::synchronize(void *context) {
    if (!context) return ENXIO;
    auto *root = static_cast<ZornHfsRoot26 *>(context);
    if (!root->gate_) return ENXIO;
    IOLockLock(root->gate_);
    const bool healthy = root->ioAdmitted_ && !root->failed_ && transportHealthy();
    IOLockUnlock(root->gate_);
    // Readonly image health only: no dirty writes, flush, drain or stop proof.
    return healthy ? 0 : ENXIO;
}

ZornHfsRoot26::Status ZornHfsRoot26::readStatus() {
    if (!gate_) return status_;
    IOLockLock(gate_);
    const Status result = status_;
    IOLockUnlock(gate_);
    return result;
}

void ZornHfsRoot26::free() {
    // Only unpinned construction failure reaches here. A created context and
    // its real owner/bounce remain retained, even after uncertain failure.
    if (gate_) { IOLockFree(gate_); gate_ = nullptr; }
    OSObject::free();
}
