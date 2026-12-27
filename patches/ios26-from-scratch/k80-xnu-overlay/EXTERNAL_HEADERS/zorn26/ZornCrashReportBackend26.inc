// SPDX-License-Identifier: BSD-2-Clause-Patent
// Normal report messages only. No process-memory, register or stack reader.
#if defined(ARM64_BOARD_CONFIG_ZORN)
static uint64_t zornCrashHelperIdentity26;
static uint32_t zornCrashLock26;
static ZornCrashReport26 zornCrash26;
static const uint8_t zornCrashRunId26[16]=ZORN_CRASH_RUN_ID26;
void zorn26_crash_helper_begin(const char *path,uint64_t identity) {
    static const char expected[]="/redwood/sbin/crash-message26";
    if(!path || !identity)return;
    unsigned i=0;while(expected[i] && expected[i]==path[i])++i;
    if(expected[i] || path[i])return;
    uint64_t empty=0;
    (void)__atomic_compare_exchange_n(&zornCrashHelperIdentity26,&empty,identity,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
}
static int zorn26_crash_target(ZornCrashReport26 *out) {
    *out=(ZornCrashReport26){0};out->version=1;
    for(unsigned i=0;i<16;++i)out->runId[i]=zornCrashRunId26[i];
    out->targetPid=__atomic_load_n(&zornSB.pid,__ATOMIC_ACQUIRE);
    if(out->targetPid)out->targetIdentity=__atomic_load_n(&zornSBUniqueId,__ATOMIC_RELAXED);
    return out->targetPid>0 && out->targetIdentity;
}
int zorn26_crash_snapshot(ZornCrashReport26 *out) {
    if(!out)return EINVAL;
    ZornCrashReport26 target;(void)zorn26_crash_target(&target);
    uint32_t empty=0;
    if(!__atomic_compare_exchange_n(&zornCrashLock26,&empty,1u,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))return EBUSY;
    *out=zornCrash26.state?zornCrash26:target;
    __atomic_store_n(&zornCrashLock26,0u,__ATOMIC_RELEASE);return 0;
}
int zorn26_crash_submit(uint64_t sender,const ZornCrashReport26 *in) {
    if(!sender || sender!=__atomic_load_n(&zornCrashHelperIdentity26,__ATOMIC_ACQUIRE))return EPERM;
    ZornCrashReport26 target;
    if(!in || !zorn26_crash_target(&target))return EINVAL;
    if(in->version!=1 || in->targetPid!=target.targetPid || in->targetIdentity!=target.targetIdentity)return EINVAL;
    for(unsigned i=0;i<16;++i)if(in->runId[i]!=target.runId[i])return EINVAL;
    if(in->state<ZornCrashPolling26 || in->state>ZornCrashError26 || in->flags&~31u || !in->polls || in->polls>40 ||
       in->files>64 || in->parseErrors>in->files || in->lastError<0 || in->lastError>4095 || in->messageLength>=128)return EINVAL;
    if(in->message[in->messageLength] || ((in->flags&ZornCrashBudget26) && (in->state!=ZornCrashTimeout26 || in->files!=64)))return EINVAL;
    for(unsigned i=0;i<in->messageLength;++i)if(!in->message[i])return EINVAL;
    if(in->state==ZornCrashFound26) {
        if(in->reportPid!=target.targetPid || !in->messageLength || !(in->flags&7u) || in->lastError || (in->flags&ZornCrashBudget26))return EINVAL;
    } else if(in->reportPid || in->messageLength || in->flags&15u)return EINVAL;
    uint32_t empty=0;
    if(!__atomic_compare_exchange_n(&zornCrashLock26,&empty,1u,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))return EBUSY;
    int result=0;
    if(zornCrash26.state>=ZornCrashFound26)result=EALREADY;
    else if(in->polls<zornCrash26.polls || in->files<zornCrash26.files || in->parseErrors<zornCrash26.parseErrors)result=EINVAL;
    else zornCrash26=*in;
    __atomic_store_n(&zornCrashLock26,0u,__ATOMIC_RELEASE);return result;
}
#endif
