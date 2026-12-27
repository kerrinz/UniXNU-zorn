// SPDX-License-Identifier: BSD-2-Clause-Patent
// Correlate scalar identities from source-owned live contexts; retain no task pointer.
#if defined(ARM64_BOARD_CONFIG_ZORN)
static uint64_t zornCorpseIdentity26;
static ZornCorpseNotify26 zornCorpseNotify26;
void zorn26_corpse_bind(uint64_t procId,uint64_t corpseId) {
    if(!zorn26_delivery_is_target(procId) || !corpseId || corpseId==UINT64_MAX)return;
    uint64_t empty=0;
    (void)__atomic_compare_exchange_n(&zornCorpseIdentity26,&empty,corpseId,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
}
static int zorn26_corpse_is_target(uint64_t id) {
    return id && id==__atomic_load_n(&zornCorpseIdentity26,__ATOMIC_ACQUIRE);
}
int zorn26_corpse_notify_begin(uint64_t id,int info) {
    if(!zorn26_corpse_is_target(id))return 0;
    uint32_t empty=0;
    if(!__atomic_compare_exchange_n(&zornCorpseNotify26.state,&empty,3u,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))return 0;
    zornCorpseNotify26.crashInfoPresent=!!info;
    __atomic_store_n(&zornCorpseNotify26.state,1u,__ATOMIC_RELEASE);return 1;
}
void zorn26_corpse_triage_begin(uint64_t id) {
    if(!zorn26_corpse_is_target(id) || __atomic_load_n(&zornCorpseNotify26.state,__ATOMIC_ACQUIRE)!=1)return;
    uint32_t empty=0;
    (void)__atomic_compare_exchange_n(&zornCorpseNotify26.triageState,&empty,1u,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
}
void zorn26_corpse_triage_end(uint64_t id,int32_t result) {
    if(!zorn26_corpse_is_target(id))return;
    uint32_t expected=1;
    if(!__atomic_compare_exchange_n(&zornCorpseNotify26.triageState,&expected,3u,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))return;
    zornCorpseNotify26.triageResult=result;
    __atomic_store_n(&zornCorpseNotify26.triageState,2u,__ATOMIC_RELEASE);
}
void zorn26_corpse_notify_end(uint64_t id,int32_t result) {
    if(!zorn26_corpse_is_target(id))return;
    uint32_t expected=1;
    if(!__atomic_compare_exchange_n(&zornCorpseNotify26.state,&expected,4u,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))return;
    zornCorpseNotify26.result=result;
    __atomic_store_n(&zornCorpseNotify26.state,2u,__ATOMIC_RELEASE);
}
void zorn26_corpse_notify_snapshot(ZornCorpseNotify26 *out) {
    *out=(ZornCorpseNotify26){0};
    uint32_t state=__atomic_load_n(&zornCorpseNotify26.state,__ATOMIC_ACQUIRE);
    // Private3 publishes entry;private4 publishes return. Payload read only after release.
    out->state=state==3?0:state==4?1:state;
    out->identityBound=__atomic_load_n(&zornCorpseIdentity26,__ATOMIC_ACQUIRE)!=0;
    if(!out->state)return;
    if(out->state)out->crashInfoPresent=zornCorpseNotify26.crashInfoPresent;
    if(state==2)out->result=zornCorpseNotify26.result;
    state=__atomic_load_n(&zornCorpseNotify26.triageState,__ATOMIC_ACQUIRE);
    out->triageState=state==3?1:state;
    if(state==2)out->triageResult=zornCorpseNotify26.triageResult;
}
#endif
