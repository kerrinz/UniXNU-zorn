/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include <IOKit/IOLocks.h>
#include <libkern/c++/OSObject.h>
#include "sparse/ArmSmmu4KLive.h"
#include "ZornGen7HwschedQueue26.h"
#include "ZornGen7RegisterConfig.h"
class ZornGen7GmuIrq26;
struct gg_reservation;struct gg_fw_block;
class ZornGen7SmmuDomain26;class ZornGen7HwschedHfi26;
// Concrete cold Gen7.9.1 current26 buffer owner. All seven source resources
// retain actual native backing,WC state,device references and VA reservations.
// Source VA bookkeeping is not SMMU mapping,hardware authority or a lease.
class ZornGen7HwschedBuffers26 final : public OSObject {
    OSDeclareDefaultStructors(ZornGen7HwschedBuffers26);
public:
    void free() override;
private:
    friend class ZornGen7SmmuDomain26;
    friend class ZornGen7HwschedHfi26;
    friend class ZornGen7HwschedServices26;
    bool copyActualLogEventCount(uint32_t &actualOutput) const;
    bool readActualLogEvent(uint32_t actualIndex,uint32_t (&actualOutput)[4]);
    static IOReturn createAndPrepare(IORecursiveLock &actualDomainGate,OSObject &actualDomainOwner,
        unsigned actualBackingBits,const gg_reservation *,size_t actualReservationCount,
        const gg_fw_block *,size_t actualFirmwareBlockCount,ZornGen7HwschedBuffers26 *&actualPartialOutput);
    bool copyPreparedRanges(ZornSmmuSparse4KRange (&actualOutput)[7]) const;
    IOReturn configureCold(ZornGen7GmuIrq26 &,uint32_t actualCoreRevision,ZornGen7RegisterConfig::KnownState actualBcl);
    // Actual startup actor must establish same-epoch HFI producer/consumer
    // quiescence before this source transition;it is not inferred from indices.
    ZornGen7Hwsched26::QueueResult resetBeforeHfiControl(OSObject &actualAuthorityOwner,
        int (*acquireActualQuiescence)(OSObject &,OSObject &actualBufferOwner));
    ZornGen7Hwsched26::ReadResult readActualFrame(ZornGen7Hwsched26::F2HQueue,uint32_t *,size_t actualCapacityBytes);
    ZornGen7Hwsched26::CommandWriteAssessment writeActualCommand(const uint32_t *,size_t actualBytes);
    struct Storage;Storage *storage_=nullptr;bool pinned_=false;
};
