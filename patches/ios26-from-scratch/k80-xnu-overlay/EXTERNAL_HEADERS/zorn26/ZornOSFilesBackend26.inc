// SPDX-License-Identifier: BSD-2-Clause-Patent
#if defined(ARM64_BOARD_CONFIG_ZORN)
typedef struct ZornOSFileIdentity26 {uint64_t id;int32_t pid;uint32_t active,pending,previous;} ZornOSFileIdentity26;
static ZornOSFileIdentity26 zornOSFileIds26[4];
static uint32_t zornOSFileRegistryLock26,zornOSFileSampleLock26;
static ZornOSFiles26 zornOSFiles26;
static int zorn26_osfiles_slot(uint64_t id) {
    if(!id)return -1;for(unsigned i=0;i<4;++i)if(__atomic_load_n(&zornOSFileIds26[i].id,__ATOMIC_ACQUIRE)==id)return (int)i;return -1;
}
void zorn26_osfiles_exec_begin(const char *path,int32_t pid,uint64_t id) {
    int slot=zorn26_osfiles_slot(id);uint32_t was=0;
    // Withdraw eligibility before any lock attempt;dropped observation cannot
    // leave a successfully replaced foreign image classified as a helper.
    if(slot>=0){was=__atomic_exchange_n(&zornOSFileIds26[slot].active,0u,__ATOMIC_ACQ_REL);__atomic_store_n(&zornOSFileIds26[slot].pending,0u,__ATOMIC_RELEASE);}
    static const char expected[]="/System/Library/CoreServices/osanalyticshelper";int target=0;
    if(path && pid>0 && id){unsigned i=0;while(expected[i]&&expected[i]==path[i])++i;target=!expected[i]&&!path[i];}
    if(slot<0 && !target)return;
    uint32_t empty=0;
    if(!__atomic_compare_exchange_n(&zornOSFileRegistryLock26,&empty,1u,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED)) {__atomic_fetch_add(&zornOSFiles26.registryDrops,1u,__ATOMIC_RELEASE);return;}
    slot=zorn26_osfiles_slot(id);
    if(slot<0){for(unsigned i=0;i<4;++i)if(!__atomic_load_n(&zornOSFileIds26[i].id,__ATOMIC_RELAXED)){slot=i;zornOSFileIds26[i].pid=pid;__atomic_store_n(&zornOSFileIds26[i].id,id,__ATOMIC_RELEASE);__atomic_fetch_add(&zornOSFiles26.tracked,1u,__ATOMIC_RELEASE);break;}}
    if(slot<0)__atomic_fetch_add(&zornOSFiles26.registryDrops,1u,__ATOMIC_RELEASE);
    else {zornOSFileIds26[slot].previous=was;__atomic_store_n(&zornOSFileIds26[slot].pending,target?1u:2u,__ATOMIC_RELEASE);}
    __atomic_store_n(&zornOSFileRegistryLock26,0u,__ATOMIC_RELEASE);
}
void zorn26_osfiles_exec_end(uint64_t id,int32_t result) {
    int slot=zorn26_osfiles_slot(id);if(slot<0)return;uint32_t empty=0;
    if(!__atomic_compare_exchange_n(&zornOSFileRegistryLock26,&empty,1u,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED)) {__atomic_store_n(&zornOSFileIds26[slot].active,0u,__ATOMIC_RELEASE);__atomic_store_n(&zornOSFileIds26[slot].pending,0u,__ATOMIC_RELEASE);__atomic_fetch_add(&zornOSFiles26.registryDrops,1u,__ATOMIC_RELEASE);return;}
    uint32_t pending=__atomic_load_n(&zornOSFileIds26[slot].pending,__ATOMIC_ACQUIRE);
    if(pending)__atomic_store_n(&zornOSFileIds26[slot].active,result?zornOSFileIds26[slot].previous:(pending==1),__ATOMIC_RELEASE);
    __atomic_store_n(&zornOSFileIds26[slot].pending,0u,__ATOMIC_RELEASE);__atomic_store_n(&zornOSFileRegistryLock26,0u,__ATOMIC_RELEASE);
}
void zorn26_osfiles_exit(uint64_t id){int slot=zorn26_osfiles_slot(id);if(slot>=0){__atomic_store_n(&zornOSFileIds26[slot].pending,0u,__ATOMIC_RELEASE);__atomic_store_n(&zornOSFileIds26[slot].active,0u,__ATOMIC_RELEASE);}}
uint32_t zorn26_osfiles_note(uint64_t id,uint32_t op,int32_t result) {
    int slot=zorn26_osfiles_slot(id);if(slot<0 || op>=4 || !__atomic_load_n(&zornOSFileIds26[slot].active,__ATOMIC_ACQUIRE))return 0;
    __atomic_fetch_add(&zornOSFiles26.calls[op],1u,__ATOMIC_RELAXED);if(result)__atomic_fetch_add(&zornOSFiles26.errors[op],1u,__ATOMIC_RELEASE);
    if(!op)return 0;uint32_t n=__atomic_load_n(&zornOSFiles26.attempts,__ATOMIC_RELAXED);
    if(n<64 && __atomic_compare_exchange_n(&zornOSFiles26.attempts,&n,n+1,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED))return (uint32_t)slot+1;
    __atomic_fetch_add(&zornOSFiles26.reservationDrops,1u,__ATOMIC_RELEASE);return 0;
}
static int zorn26_osfiles_contains(const uint8_t *p,uint32_t n,const char *word) {
    uint32_t m=0;while(word[m])++m;if(m>n)return 0;for(uint32_t i=0;i<=n-m;++i){uint32_t j=0;while(j<m&&p[i+j]==(uint8_t)word[j])++j;if(j==m)return 1;}return 0;
}
void zorn26_osfiles_commit(uint64_t id,uint32_t token,uint32_t op,int32_t result,uint32_t flags,int32_t dirfd,int32_t copyStatus,const uint8_t *path,uint32_t length) {
    if(!token || token>4 || !op || op>=4 || length>127 || (length&&!path) || __atomic_load_n(&zornOSFileIds26[token-1].id,__ATOMIC_ACQUIRE)!=id)return;
    if(copyStatus && copyStatus!=ENAMETOOLONG)__atomic_fetch_add(&zornOSFiles26.copyErrors,1u,__ATOMIC_RELEASE);
    uint32_t empty=0;if(!__atomic_compare_exchange_n(&zornOSFileSampleLock26,&empty,1u,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED)){__atomic_fetch_add(&zornOSFiles26.contention,1u,__ATOMIC_RELEASE);return;}
    ZornOSFilePath26 sample={0};sample.pid=zornOSFileIds26[token-1].pid;sample.op=op;sample.result=result;sample.flags=flags;sample.dirfd=dirfd;sample.copyStatus=copyStatus;sample.length=length;for(uint32_t i=0;i<length;++i)sample.path[i]=path[i];
    if(op==1&&!zornOSFiles26.firstWrite.op)zornOSFiles26.firstWrite=sample;
    int report=(op==1||op==3)&&(zorn26_osfiles_contains(path,length,".ips")||zorn26_osfiles_contains(path,length,"SpringBoard")||zorn26_osfiles_contains(path,length,"CrashReporter"));
    int logs=(op==1||op==3)&&zorn26_osfiles_contains(path,length,"/Logs/");uint32_t rank=report?(op==3?5u:4u):logs?(op==3?3u:2u):1u;
    if(rank>zornOSFiles26.priority || (rank==1&&zornOSFiles26.priority<=1)){zornOSFiles26.candidate=sample;zornOSFiles26.priority=rank;}
    __atomic_store_n(&zornOSFileSampleLock26,0u,__ATOMIC_RELEASE);
}
void zorn26_osfiles_snapshot(ZornOSFiles26 *out) {
    *out=(ZornOSFiles26){0};uint32_t empty=0;
    if(!__atomic_compare_exchange_n(&zornOSFileSampleLock26,&empty,1u,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))out->busy=1;
    else {out->firstWrite=zornOSFiles26.firstWrite;out->candidate=zornOSFiles26.candidate;out->priority=zornOSFiles26.priority;__atomic_store_n(&zornOSFileSampleLock26,0u,__ATOMIC_RELEASE);}
    empty=0;if(!__atomic_compare_exchange_n(&zornOSFileRegistryLock26,&empty,1u,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))out->registryBusy=1;
    else {for(unsigned i=0;i<4;++i)if(__atomic_load_n(&zornOSFileIds26[i].id,__ATOMIC_ACQUIRE)){out->pids[i]=zornOSFileIds26[i].pid;out->active[i]=__atomic_load_n(&zornOSFileIds26[i].active,__ATOMIC_ACQUIRE);}__atomic_store_n(&zornOSFileRegistryLock26,0u,__ATOMIC_RELEASE);}
    for(unsigned i=0;i<4;++i){out->errors[i]=__atomic_load_n(&zornOSFiles26.errors[i],__ATOMIC_ACQUIRE);out->calls[i]=__atomic_load_n(&zornOSFiles26.calls[i],__ATOMIC_RELAXED);}
    out->copyErrors=__atomic_load_n(&zornOSFiles26.copyErrors,__ATOMIC_ACQUIRE);out->contention=__atomic_load_n(&zornOSFiles26.contention,__ATOMIC_ACQUIRE);out->attempts=__atomic_load_n(&zornOSFiles26.attempts,__ATOMIC_RELAXED);out->tracked=__atomic_load_n(&zornOSFiles26.tracked,__ATOMIC_ACQUIRE);out->registryDrops=__atomic_load_n(&zornOSFiles26.registryDrops,__ATOMIC_ACQUIRE);out->reservationDrops=__atomic_load_n(&zornOSFiles26.reservationDrops,__ATOMIC_ACQUIRE);
}
#endif
