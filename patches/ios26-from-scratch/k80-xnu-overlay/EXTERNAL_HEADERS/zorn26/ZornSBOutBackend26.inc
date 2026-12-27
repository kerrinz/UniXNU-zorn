// SPDX-License-Identifier: BSD-2-Clause-Patent
#if defined(ARM64_BOARD_CONFIG_ZORN)
static ZornSBOut26 zornSBOutCounters26;
static uint32_t zornSBOutGapFlag26[2];
static int zorn26_sbout_is_target(uint64_t id){return zorn26_pb_output_is_target(id);}
int zorn26_sbout_target_active(uint64_t id){return zorn26_sbout_is_target(id);}
static void zorn26_sbout_gap(uint64_t id,int fd){if(fd<1||fd>2||!zorn26_sbout_is_target(id))return;__atomic_store_n(&zornSBOutGapFlag26[fd-1],1u,__ATOMIC_RELEASE);__atomic_fetch_add(&zornSBOutCounters26.gaps[fd-1],1u,__ATOMIC_RELEASE);}
// Source-owned ordinary text observations, not method completion or authority.
static uint32_t zornPBOrdinaryMarkers26;
static void zorn26_sbout_mark_source_line(const uint8_t *p,uint32_t n,int partial) {
    if(partial)return;
    static const char *const messages[]={"PB build enter","PB report enter","PB report create",
        "PB build returned","PB report returned"};
    for(unsigned k=0;k<sizeof(messages)/sizeof(messages[0]);++k){
        uint32_t size=0;while(messages[k][size])++size;
        if(n!=size)continue;
        uint32_t i=0;while(i<n && p[i]==(uint8_t)messages[k][i])++i;
        if(i==n)__atomic_fetch_or(&zornPBOrdinaryMarkers26,1u<<k,__ATOMIC_RELEASE);
    }
}
uint32_t zorn26_pb_source_markers(void) {
    return __atomic_load_n(&zornPBOrdinaryMarkers26,__ATOMIC_ACQUIRE);
}
#include "ZornSBOutChannel1Backend26.inc"
#include "ZornSBOutChannel2Backend26.inc"
int zorn26_sbout_reserve(uint64_t id,int fd){
    if(fd<1||fd>2||!zorn26_sbout_is_target(id))return 0;uint32_t n=__atomic_load_n(&zornSBOutCounters26.reservations,__ATOMIC_RELAXED);
    if(n>=32||!__atomic_compare_exchange_n(&zornSBOutCounters26.reservations,&n,n+1,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED)){__atomic_fetch_add(&zornSBOutCounters26.reservationDrops,1u,__ATOMIC_RELEASE);zorn26_sbout_gap(id,fd);return 0;}
    int okay=fd==1?zorn26_sbout1_reserve(id):zorn26_sbout2_reserve(id);
    if(!okay){__atomic_fetch_add(&zornSBOutCounters26.reservationDrops,1u,__ATOMIC_RELEASE);zorn26_sbout_gap(id,fd);}return okay;
}
void zorn26_sbout_skip(uint64_t id,int fd,uint32_t reason){if(fd<1||fd>2||reason<1||reason>4||!zorn26_sbout_is_target(id))return;__atomic_fetch_add(&zornSBOutCounters26.metadata[fd-1].skip[reason-1],1u,__ATOMIC_RELEASE);__atomic_fetch_add(&zornSBOutCounters26.vectorSkips[fd-1],1u,__ATOMIC_RELEASE);if(fd==1)zorn26_sbout1_skip(id);else zorn26_sbout2_skip(id);}
void zorn26_sbout_iov_seen(uint64_t id,int fd,int32_t count){if(fd>=1&&fd<=2&&zorn26_sbout_is_target(id))__atomic_store_n(&zornSBOutCounters26.metadata[fd-1].lastIov,count,__ATOMIC_RELAXED);}
void zorn26_sbout_meta_end(uint64_t id,int fd,uint32_t reason,int32_t count,int32_t type,int64_t accepted,int32_t error){
    if(fd<1||fd>2||reason<1||reason>4||!zorn26_sbout_is_target(id))return;ZornSBOutMeta26 *m=&zornSBOutCounters26.metadata[fd-1];uint32_t empty=0;
    if(!__atomic_compare_exchange_n(&m->firstState,&empty,1u,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED))return;
    m->firstReason=reason;m->firstIov=count;m->firstType=type;m->firstAccepted=accepted;m->firstError=error;__atomic_store_n(&m->firstState,2u,__ATOMIC_RELEASE);
}
void zorn26_sbout_multi(uint64_t id,int fd){if(fd>=1&&fd<=2&&zorn26_sbout_is_target(id))__atomic_fetch_add(&zornSBOutCounters26.multiIov[fd-1],1u,__ATOMIC_RELEASE);}
void zorn26_sbout_result(uint64_t id,int fd,int error,int64_t accepted,int armed){
    if(fd<1||fd>2||!zorn26_sbout_is_target(id))return;
    if(error){__atomic_fetch_add(&zornSBOutCounters26.nativeErrors[fd-1],1u,__ATOMIC_RELEASE);zorn26_sbout_gap(id,fd);}
    else if(!accepted)__atomic_fetch_add(&zornSBOutCounters26.zeroReturns[fd-1],1u,__ATOMIC_RELEASE);
    else if(accepted<0)zorn26_sbout_invalid(id,fd);
    else if(!armed)zorn26_sbout_gap(id,fd);
}
void zorn26_sbout_invalid(uint64_t id,int fd){if(fd<1||fd>2||!zorn26_sbout_is_target(id))return;__atomic_fetch_add(&zornSBOutCounters26.invalidAccept[fd-1],1u,__ATOMIC_RELEASE);zorn26_sbout_gap(id,fd);if(fd==1)zorn26_sbout1_skip(id);else zorn26_sbout2_skip(id);}
void zorn26_sbout_commit(uint64_t id,int fd,const uint8_t *p,uint32_t n,uint64_t bytes,int32_t error){if(fd==1)zorn26_sbout1_commit(id,p,n,bytes,error);else if(fd==2)zorn26_sbout2_commit(id,p,n,bytes,error);}
void zorn26_sbout_snapshot(ZornSBOut26 *out){
    *out=(ZornSBOut26){0};ZornOrdinaryLog26 full;
    for(unsigned k=0;k<2;++k){if(!k)zorn26_sbout1_snapshot(&full);else zorn26_sbout2_snapshot(&full);ZornSBOutLog26 *d=&out->channel[k];
        d->probes=full.probes;d->writes=full.writes;d->copyErrors=full.copyErrors;d->contention=full.contention;d->busy=full.busy;d->skipped=full.skipped;d->priority=full.priority;d->truncated=full.truncated;d->length=full.length;d->nativeBytes=full.nativeBytes;d->historyLength=full.historyLength;d->historyTruncated=full.historyTruncated;d->redactions=full.redactions;d->deniedLines=full.deniedLines;d->partialLine=full.partialLine;d->overflowLines=full.overflowLines;
        for(uint32_t i=0;i<full.length;++i)d->message[i]=full.message[i];
        uint32_t offset = zorn26_sbout_history_offset(out, k);
        uint32_t count = zorn26_sbout_history_count(out, k);
        // Record the tail of retained ordinary text within the shared record pool.
        const uint32_t sourceOffset = full.historyLength - count;
        for (uint32_t i = 0; i < count; ++i) {
            out->history[offset + i] = full.history[sourceOffset + i];
        }
        ZornSBOutMeta26 *meta=&out->metadata[k],*source=&zornSBOutCounters26.metadata[k];
        for(unsigned i=0;i<4;++i)meta->skip[i]=__atomic_load_n(&source->skip[i],__ATOMIC_ACQUIRE);meta->lastIov=__atomic_load_n(&source->lastIov,__ATOMIC_RELAXED);meta->firstState=__atomic_load_n(&source->firstState,__ATOMIC_ACQUIRE);
        if(meta->firstState==2){meta->firstReason=source->firstReason;meta->firstIov=source->firstIov;meta->firstType=source->firstType;meta->firstAccepted=source->firstAccepted;meta->firstError=source->firstError;}
        out->nativeErrors[k]=__atomic_load_n(&zornSBOutCounters26.nativeErrors[k],__ATOMIC_ACQUIRE);out->zeroReturns[k]=__atomic_load_n(&zornSBOutCounters26.zeroReturns[k],__ATOMIC_ACQUIRE);out->vectorSkips[k]=__atomic_load_n(&zornSBOutCounters26.vectorSkips[k],__ATOMIC_ACQUIRE);out->invalidAccept[k]=__atomic_load_n(&zornSBOutCounters26.invalidAccept[k],__ATOMIC_ACQUIRE);out->gaps[k]=__atomic_load_n(&zornSBOutCounters26.gaps[k],__ATOMIC_ACQUIRE);out->multiIov[k]=__atomic_load_n(&zornSBOutCounters26.multiIov[k],__ATOMIC_ACQUIRE);
    }
    out->reservations=__atomic_load_n(&zornSBOutCounters26.reservations,__ATOMIC_RELAXED);out->reservationDrops=__atomic_load_n(&zornSBOutCounters26.reservationDrops,__ATOMIC_ACQUIRE);
}
#endif
