// SPDX-License-Identifier: BSD-2-Clause-Patent
#if defined(ARM64_BOARD_CONFIG_ZORN)
static uint64_t zornOSAnalyticsIdentity26;
static ZornOSAnalytics26 zornOSAnalytics26;
void zorn26_osanalytics_begin(const char *path,int32_t pid,uint64_t id) {
    static const char expected[]="/System/Library/CoreServices/osanalyticshelper";
    if(!path || pid<=0 || !id)return;
    unsigned i=0;while(expected[i] && expected[i]==path[i])++i;if(expected[i] || path[i])return;
    __atomic_fetch_add(&zornOSAnalytics26.attempts,1u,__ATOMIC_RELAXED);uint64_t empty=0;
    if(__atomic_compare_exchange_n(&zornOSAnalyticsIdentity26,&empty,id,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED))__atomic_store_n(&zornOSAnalytics26.pid,pid,__ATOMIC_RELEASE);
}
static void zorn26_osanalytics_result(uint64_t id,uint32_t *state,int32_t *dest,int32_t result) {
    if(!id || id!=__atomic_load_n(&zornOSAnalyticsIdentity26,__ATOMIC_RELAXED))return;
    uint32_t empty=0;if(!__atomic_compare_exchange_n(state,&empty,1u,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))return;
    *dest=result;__atomic_store_n(state,2u,__ATOMIC_RELEASE);
}
void zorn26_osanalytics_activation_end(uint64_t id,int32_t result){zorn26_osanalytics_result(id,&zornOSAnalytics26.activationState,&zornOSAnalytics26.activationResult,result);}
void zorn26_osanalytics_exit(uint64_t id,int32_t status){zorn26_osanalytics_result(id,&zornOSAnalytics26.exitState,&zornOSAnalytics26.exitStatus,status);}
void zorn26_osanalytics_snapshot(ZornOSAnalytics26 *out) {
    *out=(ZornOSAnalytics26){0};out->pid=__atomic_load_n(&zornOSAnalytics26.pid,__ATOMIC_ACQUIRE);out->attempts=__atomic_load_n(&zornOSAnalytics26.attempts,__ATOMIC_RELAXED);
    if(out->pid){out->activationState=__atomic_load_n(&zornOSAnalytics26.activationState,__ATOMIC_ACQUIRE);if(out->activationState==2)out->activationResult=zornOSAnalytics26.activationResult;out->exitState=__atomic_load_n(&zornOSAnalytics26.exitState,__ATOMIC_ACQUIRE);if(out->exitState==2)out->exitStatus=zornOSAnalytics26.exitStatus;}
}
#endif
