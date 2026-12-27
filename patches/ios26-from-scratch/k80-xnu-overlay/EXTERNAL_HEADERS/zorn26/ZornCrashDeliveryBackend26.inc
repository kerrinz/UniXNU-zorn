// SPDX-License-Identifier: BSD-2-Clause-Patent
// Source-owned scalar observations only. No IPC payload, task memory or stack reader.
#if defined(ARM64_BOARD_CONFIG_ZORN)
static ZornCrashDelivery26 zornDelivery26;
static ZornReporter26 zornReporter26;
static uint64_t zornReporterIdentity26;
static uint32_t zornReporterLock26;
static int zorn26_delivery_is_target(uint64_t id) {
    return id && id==__atomic_load_n(&zornSBUniqueId,__ATOMIC_RELAXED);
}
static int zorn26_delivery_claim(uint64_t id,uint32_t *state,uint32_t expected) {
    return zorn26_delivery_is_target(id) && __atomic_compare_exchange_n(state,&expected,expected==0?1u:3u,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED);
}
void zorn26_delivery_prepare(uint64_t id,uint64_t flags,uint32_t source,uint32_t current) {
    if(!zorn26_delivery_claim(id,&zornDelivery26.prepareState,0))return;
    zornDelivery26.reasonFlags=flags;zornDelivery26.corpseSource=!!source;zornDelivery26.currentProcess=!!current;
    __atomic_store_n(&zornDelivery26.prepareState,2u,__ATOMIC_RELEASE);
}
void zorn26_delivery_notify_begin(uint64_t id) {
    (void)zorn26_delivery_claim(id,&zornDelivery26.notifyState,0);
}
void zorn26_delivery_notify_end(uint64_t id,int32_t result,uint32_t requested) {
    if(!zorn26_delivery_claim(id,&zornDelivery26.notifyState,1))return;
    zornDelivery26.notifyResult=result;zornDelivery26.corpseRequested=!!requested;
    __atomic_store_n(&zornDelivery26.notifyState,2u,__ATOMIC_RELEASE);
}
void zorn26_delivery_mark_begin(uint64_t id) {
    (void)zorn26_delivery_claim(id,&zornDelivery26.markState,0);
}
void zorn26_delivery_mark_end(uint64_t id,int32_t result) {
    if(!zorn26_delivery_claim(id,&zornDelivery26.markState,1))return;
    zornDelivery26.markResult=result;
    __atomic_store_n(&zornDelivery26.markState,2u,__ATOMIC_RELEASE);
}
static uint32_t zorn26_delivery_public_state(uint32_t *state) {
    const uint32_t value=__atomic_load_n(state,__ATOMIC_ACQUIRE);return value==3?1:value;
}
void zorn26_delivery_snapshot(ZornCrashDelivery26 *out) {
    *out=(ZornCrashDelivery26){0};
    out->prepareState=zorn26_delivery_public_state(&zornDelivery26.prepareState);
    if(out->prepareState==2) {
        out->reasonFlags=zornDelivery26.reasonFlags;out->corpseSource=zornDelivery26.corpseSource;
        out->currentProcess=zornDelivery26.currentProcess;
    }
    out->notifyState=zorn26_delivery_public_state(&zornDelivery26.notifyState);
    if(out->notifyState==2) {out->notifyResult=zornDelivery26.notifyResult;out->corpseRequested=zornDelivery26.corpseRequested;}
    out->markState=zorn26_delivery_public_state(&zornDelivery26.markState);
    if(out->markState==2)out->markResult=zornDelivery26.markResult;
}
void zorn26_reporter_begin(const char *path,int32_t pid,uint64_t id) {
    static const char expected[]="/System/Library/CoreServices/ReportCrash";
    if(!path || pid<=0 || !id)return;
    unsigned i=0;while(expected[i] && expected[i]==path[i])++i;
    if(expected[i] || path[i])return;
    __atomic_fetch_add(&zornReporter26.attempts,1u,__ATOMIC_RELAXED);
    uint64_t empty=0;
    if(__atomic_compare_exchange_n(&zornReporterIdentity26,&empty,id,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED))
        __atomic_store_n(&zornReporter26.pid,pid,__ATOMIC_RELEASE);
}
static int zorn26_reporter_is_target(uint64_t id) {
    return id && id==__atomic_load_n(&zornReporterIdentity26,__ATOMIC_RELAXED);
}
static void zorn26_reporter_result(uint64_t id,uint32_t *state,int32_t *dest,int32_t result) {
    if(!zorn26_reporter_is_target(id))return;
    uint32_t empty=0;
    if(!__atomic_compare_exchange_n(state,&empty,1u,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))return;
    *dest=result;__atomic_store_n(state,2u,__ATOMIC_RELEASE);
}
void zorn26_reporter_activation_end(uint64_t id,int32_t result) {
    zorn26_reporter_result(id,&zornReporter26.activationState,&zornReporter26.activationResult,result);
}
void zorn26_reporter_exit(uint64_t id,int32_t status) {
    zorn26_reporter_result(id,&zornReporter26.exitState,&zornReporter26.exitStatus,status);
}
int zorn26_reporter_write_reserve(uint64_t id) {
    if(!zorn26_reporter_is_target(id))return 0;
    uint32_t old=__atomic_load_n(&zornReporter26.writes,__ATOMIC_RELAXED);
    if(old>=32)return 0;
    return __atomic_compare_exchange_n(&zornReporter26.writes,&old,old+1,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED);
}
void zorn26_reporter_write_commit(uint64_t id,int32_t error,const uint8_t *bytes,uint32_t length,uint64_t nativeBytes,int32_t copyError) {
    if(!zorn26_reporter_is_target(id))return;
    if(error) {
        int32_t empty=0;
        (void)__atomic_compare_exchange_n(&zornReporter26.firstWriteError,&empty,error,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED);
        __atomic_fetch_add(&zornReporter26.nativeErrors,1u,__ATOMIC_RELEASE);return;
    }
    if(copyError || !bytes || !length || length>64 || nativeBytes<length) {
        __atomic_fetch_add(&zornReporter26.copyErrors,1u,__ATOMIC_RELEASE);return;
    }
    uint32_t empty=0;
    if(!__atomic_compare_exchange_n(&zornReporterLock26,&empty,1u,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED)) {
        __atomic_fetch_add(&zornReporter26.contention,1u,__ATOMIC_RELEASE);return;
    }
    uint32_t keep=zornReporter26.length;if(keep>64-length)keep=64-length;
    uint32_t skip=zornReporter26.length-keep;
    for(uint32_t i=0;i<keep;++i)zornReporter26.tail[i]=zornReporter26.tail[skip+i];
    for(uint32_t i=0;i<length;++i)zornReporter26.tail[keep+i]=bytes[i];
    zornReporter26.length=keep+length;
    zornReporter26.nativeBytes=UINT64_MAX-zornReporter26.nativeBytes<nativeBytes?UINT64_MAX:zornReporter26.nativeBytes+nativeBytes;
    __atomic_store_n(&zornReporterLock26,0u,__ATOMIC_RELEASE);
}
void zorn26_reporter_snapshot(ZornReporter26 *out) {
    *out=(ZornReporter26){0};
    out->attempts=__atomic_load_n(&zornReporter26.attempts,__ATOMIC_RELAXED);
    out->pid=__atomic_load_n(&zornReporter26.pid,__ATOMIC_ACQUIRE);
    if(out->pid) {
        out->activationState=__atomic_load_n(&zornReporter26.activationState,__ATOMIC_ACQUIRE);
        if(out->activationState==2)out->activationResult=zornReporter26.activationResult;
        out->exitState=__atomic_load_n(&zornReporter26.exitState,__ATOMIC_ACQUIRE);
        if(out->exitState==2)out->exitStatus=zornReporter26.exitStatus;
    }
    out->nativeErrors=__atomic_load_n(&zornReporter26.nativeErrors,__ATOMIC_ACQUIRE);
    out->copyErrors=__atomic_load_n(&zornReporter26.copyErrors,__ATOMIC_ACQUIRE);
    out->contention=__atomic_load_n(&zornReporter26.contention,__ATOMIC_ACQUIRE);
    if(out->nativeErrors)out->firstWriteError=__atomic_load_n(&zornReporter26.firstWriteError,__ATOMIC_RELAXED);
    out->writes=__atomic_load_n(&zornReporter26.writes,__ATOMIC_RELAXED);
    uint32_t empty=0;
    if(!__atomic_compare_exchange_n(&zornReporterLock26,&empty,1u,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED)) {out->busy=1;return;}
    out->nativeBytes=zornReporter26.nativeBytes;out->length=zornReporter26.length;
    for(uint32_t i=0;i<out->length;++i)out->tail[i]=zornReporter26.tail[i];
    __atomic_store_n(&zornReporterLock26,0u,__ATOMIC_RELEASE);
}
#endif
