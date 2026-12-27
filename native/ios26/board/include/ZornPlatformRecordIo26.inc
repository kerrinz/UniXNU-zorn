// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included in the real UFS core: same actual lock, DMA, CDB and response path.
namespace {
unsigned platformRecordAttempted = 0;
// Fixed native-owned scratch, not a model, physical address or kernel stack.
alignas(64) uint8_t platformRecordHeader[4096], platformRecordEntries[8192];
alignas(64) uint8_t platformRecordPage[4096], platformRecordReadback[4096];
}
static IOReturn persistPlatformRecordOnceImpl(const Hp26Record &record, PlatformRecordObservation &out, const ZornLogContextRecord26 *context)
{
    if (out.attempted || !preemption_enabled() || ml_at_interrupt_context() || !ml_get_interrupts_enabled() ||
        !hp26_valid(&record,kZornPlatformRecordTrial) || (context && !zorn26_log_context_valid(context,record.run_id)) || !gHost.ready || gHost.poisoned || !gHost.lock ||
        !gHost.virt || !gHost.hc || gLogEnabled || gLogArmed || gRecoveryArmed ||
        gZornDataMode || gZornDataOpened) return kIOReturnNotPermitted;
    unsigned empty=0;
    if (!__atomic_compare_exchange_n(&platformRecordAttempted,&empty,1u,false,
                                     __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return kIOReturnExclusiveAccess;
    out.attempted=true;
    const uint64_t lbas[4]={1,2,ZornPlatformGpt26::BackupHeaderLba,ZornPlatformGpt26::BackupEntriesLba};
    for (unsigned i=0;i<3;++i) {
        const bool header=(i&1u)==0;
        out.GPTReadRaw=read4k(0,lbas[i],header?1:2,header?platformRecordHeader:platformRecordEntries);
        ++out.GPTReadsReturned;
        if(out.GPTReadRaw!=kIOReturnSuccess)return out.GPTReadRaw;
        if(i==1 && !ZornPlatformGpt26::primary(platformRecordHeader,platformRecordEntries))return kIOReturnNotPermitted;
    }
    // Preserve the544-byte base record;optional CRC-bound context stays in this
    // one existing log page. No record can claim its own later readback result.
    bzero(platformRecordPage,sizeof(platformRecordPage));
    memcpy(platformRecordPage,&record,sizeof(record));
    if(context)memcpy(platformRecordPage+ZornLogContextOffset26,context,sizeof(*context));
    // Use the existing lock acquisition of the final backup-GPT read for
    // the write and readback as well. A root read cannot acquire the lock
    // between validation and the one permitted write.
    IOLockLock(gHost.lock);
    out.writerLockObtained=true;
    const auto finish=[&](IOReturn status) {
        IOLockUnlock(gHost.lock);
        return status;
    };
    if(!gHost.ready || gHost.poisoned)return finish(kIOReturnNotReady);
    out.GPTReadRaw=read4kLocked(0,lbas[3],2,platformRecordEntries);
    ++out.GPTReadsReturned;
    if(out.GPTReadRaw!=kIOReturnSuccess)return finish(out.GPTReadRaw);
    if(!ZornPlatformGpt26::backup(platformRecordHeader,platformRecordEntries))return finish(kIOReturnNotPermitted);
    out.GPTPairMatched=true;
    if(!gHost.ready || gHost.poisoned || !hostClearUcd())return finish(kIOReturnNotReady);
    gLogLba=ZornPlatformGpt26::LogLba;gLogBlocks=1;gLogEnabled=true;gLogArmed=true;
    memcpy(gHost.virt+kDataOffset,platformRecordPage,4096);
    const uint32_t lba=ZornPlatformGpt26::LogLba;
    const uint8_t cdb[10]={0x2a,0x08,uint8_t(lba>>24),uint8_t(lba>>16),uint8_t(lba>>8),uint8_t(lba),0,0,1,0};
    uint32_t scsi=0xffff;
    out.writeRaw=hostScsiDir(0,cdb,10,1,4096,2000000,&scsi);out.writeReturned=true;
    // Source-local command admission is withdrawn even after an unknown
    // failure. The core already quarantines outstanding DMA; resources stay.
    gLogArmed=false;gLogEnabled=false;gLogBlocks=0;gLogLba=0;
    if(out.writeRaw!=kIOReturnSuccess)return finish(out.writeRaw);
    out.readbackRaw=read4kLocked(0,lba,1,platformRecordReadback);out.readbackReturned=true;
    if(out.readbackRaw!=kIOReturnSuccess)return finish(out.readbackRaw);
    out.readbackMatched=memcmp(platformRecordPage,platformRecordReadback,4096)==0;
    return finish(out.readbackMatched?kIOReturnSuccess:kIOReturnIOError);
}

IOReturn persistPlatformRecordOnce(const Hp26Record &record,PlatformRecordObservation &out) {
    return persistPlatformRecordOnceImpl(record,out,nullptr);
}
IOReturn persistPlatformRecordWithContextOnce(const Hp26Record &record,const ZornLogContextRecord26 &context,PlatformRecordObservation &out) {
    return persistPlatformRecordOnceImpl(record,out,&context);
}
