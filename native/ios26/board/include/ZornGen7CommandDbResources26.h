// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOLocks.h>
#include "ZornGen7CommandDbResourceReader.h"
extern "C" {
#include "ZornCommandDbFile.h"
}
namespace ZornGen7Rpmh {struct OwnedArcSourcesResult;class NativeCommandCache;class NativeReservation;}
// Actual complete stable CPU-readable descriptor/source owner required;the
// private-capture route freezes CPU-owned data without claiming external
// firmware stability. Neither provenance is hardware execution authority.
// This Linux resource API route does not qualify an expected global version,
// invent a file header,authorize a map,or publish clock/GPU readiness.
class ZornGen7CommandDbResources26 final : public OSObject,public ZornGen7Rpmh::NativeCommandDbResourceReader {
    OSDeclareDefaultStructors(ZornGen7CommandDbResources26);
public:
    struct Resource {
        uint8_t id[8]{};
        uint32_t address=0;
        uint16_t directorySlaveId=0,slaveVersion=0,auxBytes=0;
        uint32_t addressSlaveId=0,matchingEntries=0;
    };
    struct Result {
        bool privateCaptureOrigin=false;size_t entryCount=0;
        bool lengthReturned=false,readReturned=false,decoderReturned=false;
        uint64_t sourceBytes=0,bytesRead=0;
        ZornCommandDbFileStatus decoderStatus=ZCDF_ARGUMENT;
        bool headerObserved=false,standaloneDeclared=false,dataReady=false;
        uint32_t observedGlobalVersion=0;
    };
    static IOReturn create(IOService &,IOMemoryDescriptor &actualCompleteStableSnapshot,
        OSObject &actualSourceStorageOwner,ZornGen7CommandDbResources26 *&actualPartialOutput);
    // Actual frozen kernel buffer,not an Observation-to-resource conversion.
    // Its provenance says captured CPU data,not stable external firmware or a
    // clock/power/security/SMMU grant. Existing hardware gates remain separate.
    static IOReturn createFromPrivateCapture(IOService &,class IOBufferMemoryDescriptor &,
        OSObject &actualCaptureStorageOwner,ZornGen7CommandDbResources26 *&);
    // Canonical padded eight-byte resource ID,as in Linux cmd_db_get_header.
    // Failed lookups leave every output unchanged. No byte-pointer borrow.
    IOReturn copyAddress(const uint8_t (&id)[8],Resource &actualMetadata);
    IOReturn copyResource(const uint8_t (&id)[8],Resource &actualMetadata,
        void *actualAuxDestination,size_t capacity);
    ZornGen7Rpmh::CommandDbReadStatus copyActualStandalone(bool &) override;
    IOReturn prepareIccVoter(class ZornGen7IccInputs26 &,class ZornGen7RscRuntime26 &,
        ZornGen7Rpmh::NativeCommandCache &,ZornGen7Rpmh::NativeReservation &);
    ZornGen7Rpmh::CommandDbReadStatus copyActualAddress(const uint8_t (&id)[8],
        ZornGen7Rpmh::CommandDbResource &) override;
    ZornGen7Rpmh::CommandDbReadStatus copyActualAuxPrefix(const uint8_t (&id)[8],
        ZornGen7Rpmh::CommandDbResource &,void *,size_t,size_t) override;
    IOReturn prepareHostTables(IORecursiveLock &,class ZornGen7DarwinBoardOwner &,
        const struct ZornGen7HostTableSelection26 &,class ZornGen7HostTables26 *&);
    ZornGen7Rpmh::CommandDbReadStatus copyActualResource(const uint8_t (&id)[8],
        ZornGen7Rpmh::CommandDbResource &,void *,size_t) override;
    ZornGen7Rpmh::OwnedArcSourcesResult constructArcSources(class ZornGen7DarwinBoardOwner &,
        const uint8_t (&actualSourceDigest)[32]);
    IOReturn bindToClockOwner(class ZornGen7DarwinBoardOwner &);
    Result readResult();
    void free() override;
private:
    static IOReturn createImpl(IOService &,IOMemoryDescriptor &,OSObject &,ZornGen7CommandDbResources26 *&,bool);
    IOReturn copy(const uint8_t (&)[8],Resource &,void *,size_t,bool,size_t prefixLimit=SIZE_MAX);
    struct Storage;Storage *storage_=nullptr;IOLock *gate_=nullptr;bool pinned_=false;
    uint32_t constructionReturned_=0;
};
