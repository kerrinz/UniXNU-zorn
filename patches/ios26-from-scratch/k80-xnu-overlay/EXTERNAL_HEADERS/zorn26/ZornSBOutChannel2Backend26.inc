// SPDX-License-Identifier: BSD-2-Clause-Patent
// Ordinary text written to the exact already-observed log file only.
#if defined(ARM64_BOARD_CONFIG_ZORN)
static ZornOrdinaryLog26 zornOrdinaryLog26Out2;
static uint32_t zornOrdinaryLogLock26Out2;
static uint8_t zornLogPending26Out2[1024];
static uint32_t zornLogPendingLength26Out2,zornLogPendingOverflow26Out2;
int zorn26_sbout2_reserve(uint64_t id) {
    if(!zorn26_sbout_is_target(id))return 0;
    uint32_t n=__atomic_load_n(&zornOrdinaryLog26Out2.probes,__ATOMIC_RELAXED);
    if(n>=32)return 0;
    return __atomic_compare_exchange_n(&zornOrdinaryLog26Out2.probes,&n,n+1,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED);
}
void zorn26_sbout2_path_result(uint64_t id,int32_t error,int matched) {
    if(!zorn26_sbout_is_target(id))return;
    if(error) {
        int32_t empty=0;(void)__atomic_compare_exchange_n(&zornOrdinaryLog26Out2.firstError,&empty,error,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED);
        __atomic_fetch_add(&zornOrdinaryLog26Out2.pathErrors,1u,__ATOMIC_RELEASE);
    }else if(matched)__atomic_fetch_add(&zornOrdinaryLog26Out2.matched,1u,__ATOMIC_RELEASE);
}
void zorn26_sbout2_skip(uint64_t id) {
    if(zorn26_sbout_is_target(id))__atomic_fetch_add(&zornOrdinaryLog26Out2.skipped,1u,__ATOMIC_RELEASE);
}
static int zorn26_sbout2_contains(const uint8_t *p,uint32_t n,const char *word) {
    uint32_t m=0;while(word[m])++m;if(m>n)return 0;
    for(uint32_t i=0;i<=n-m;++i) {
        uint32_t j=0;for(;j<m;++j){uint8_t c=p[i+j];if(c>='A'&&c<='Z')c+='a'-'A';if(c!=(uint8_t)word[j])break;}
        if(j==m)return 1;
    }return 0;
}
static int zorn26_sbout2_hex(uint8_t c){return (c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F');}
static void zorn26_sbout2_publish_line(ZornOrdinaryLog26 *s,const uint8_t *p,uint32_t n,int partial) {
    if(!n)return;
    const char *const excluded[]={"backtrace","registers:","thread state","threadstate","stack trace","stackshot","binary images:","trap ","made by:","signal ","+0x"};int deny=0;
    for(unsigned k=0;k<sizeof(excluded)/sizeof(excluded[0]);++k)if(zorn26_sbout2_contains(p,n,excluded[k]))deny=1;
    uint32_t at=0;while(at<n && (p[at]==' '||p[at]=='\t'))++at;
    if(at+1<n && p[at]=='0' && (p[at+1]=='x'||p[at+1]=='X'))deny=1;
    uint32_t digits=at;while(digits<n && p[digits]>='0'&&p[digits]<='9')++digits;
    if(digits>at && digits<n && (p[digits]==' '||p[digits]=='\t') && zorn26_sbout2_contains(p,n,"0x"))deny=1;
    if(deny){++s->deniedLines;return;}
    uint8_t clean[1024];uint32_t used=0;int clipped=0;
    for(uint32_t i=0;i<n;) {
        if(i+2<n && p[i]=='0'&&(p[i+1]=='x'||p[i+1]=='X')&&zorn26_sbout2_hex(p[i+2])) {
            static const uint8_t label[5]={'[','h','e','x',']'};if(used>sizeof(clean)-5){clipped=1;break;}
            for(unsigned k=0;k<5;++k)clean[used++]=label[k];i+=2;while(i<n&&zorn26_sbout2_hex(p[i]))++i;++s->redactions;
        }else {if(used==sizeof(clean)){clipped=1;break;}clean[used++]=(p[i]>=32&&p[i]<127)?p[i]:' ';++i;}
    }
    if(!used)return;
    zorn26_sbout_mark_source_line(clean,used,partial);
    if(s->historyLength<=ZornOrdinarySourceBytes26-used && s->historyLength+used<ZornOrdinarySourceBytes26) {
        for(uint32_t i=0;i<used;++i)s->history[s->historyLength++]=clean[i];s->history[s->historyLength++]='\n';
    }else s->historyTruncated=1;
    if(clipped)s->historyTruncated=1;
    uint32_t rank=zorn26_sbout2_contains(clean,used,"springboard")?2:1;
    const char *const errors[]={"error","fail","refus","denied","unable","abort","assert"};
    for(unsigned k=0;k<sizeof(errors)/sizeof(errors[0]);++k)if(zorn26_sbout2_contains(clean,used,errors[k]))rank=3;
    if(rank>=s->priority){uint32_t keep=used<127?used:127;for(uint32_t i=0;i<keep;++i)s->message[i]=clean[i];s->priority=rank;s->length=keep;s->truncated=(used>127||clipped||partial);}
    if(partial)s->partialLine=1;
}
void zorn26_sbout2_commit(uint64_t id,const uint8_t *bytes,uint32_t length,uint64_t nativeBytes,int32_t copyError) {
    if(!zorn26_sbout_is_target(id))return;
    __atomic_fetch_add(&zornOrdinaryLog26Out2.writes,1u,__ATOMIC_RELEASE);
    if(copyError || !bytes || !length || length>512 || nativeBytes<length) {
        zorn26_sbout_gap(id,2);__atomic_fetch_add(&zornOrdinaryLog26Out2.copyErrors,1u,__ATOMIC_RELEASE);return;
    }
    uint32_t empty=0;
    if(!__atomic_compare_exchange_n(&zornOrdinaryLogLock26Out2,&empty,1u,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED)) {
        zorn26_sbout_gap(id,2);__atomic_fetch_add(&zornOrdinaryLog26Out2.contention,1u,__ATOMIC_RELEASE);return;
    }
    if(__atomic_exchange_n(&zornSBOutGapFlag26[1],0u,__ATOMIC_ACQ_REL)){zornLogPendingLength26Out2=0;zornLogPendingOverflow26Out2=1;zornOrdinaryLog26Out2.historyTruncated=1;}
    zornOrdinaryLog26Out2.nativeBytes=UINT64_MAX-zornOrdinaryLog26Out2.nativeBytes<nativeBytes?UINT64_MAX:zornOrdinaryLog26Out2.nativeBytes+nativeBytes;
    if(nativeBytes>length){zornOrdinaryLog26Out2.historyTruncated=1;zornLogPendingLength26Out2=0;zornLogPendingOverflow26Out2=1;}
    for(uint32_t i=0;i<length;++i) {
        if(bytes[i]=='\n') {
            if(!zornLogPendingOverflow26Out2)zorn26_sbout2_publish_line(&zornOrdinaryLog26Out2,zornLogPending26Out2,zornLogPendingLength26Out2,0);
            else ++zornOrdinaryLog26Out2.overflowLines;
            zornLogPendingLength26Out2=zornLogPendingOverflow26Out2=0;
        }else if(!zornLogPendingOverflow26Out2) {
            if(zornLogPendingLength26Out2<sizeof(zornLogPending26Out2))zornLogPending26Out2[zornLogPendingLength26Out2++]=bytes[i];
            else {zornLogPendingOverflow26Out2=1;zornOrdinaryLog26Out2.historyTruncated=1;}
        }
    }
    __atomic_store_n(&zornOrdinaryLogLock26Out2,0u,__ATOMIC_RELEASE);
}
void zorn26_sbout2_snapshot(ZornOrdinaryLog26 *out) {
    *out=(ZornOrdinaryLog26){0};uint32_t empty=0;
    if(!__atomic_compare_exchange_n(&zornOrdinaryLogLock26Out2,&empty,1u,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))out->busy=1;
    else {
        out->priority=zornOrdinaryLog26Out2.priority;out->truncated=zornOrdinaryLog26Out2.truncated;
        out->length=zornOrdinaryLog26Out2.length;out->nativeBytes=zornOrdinaryLog26Out2.nativeBytes;
        for(uint32_t i=0;i<out->length;++i)out->message[i]=zornOrdinaryLog26Out2.message[i];
        out->historyLength=zornOrdinaryLog26Out2.historyLength;out->historyTruncated=zornOrdinaryLog26Out2.historyTruncated;
        out->redactions=zornOrdinaryLog26Out2.redactions;out->deniedLines=zornOrdinaryLog26Out2.deniedLines;out->overflowLines=zornOrdinaryLog26Out2.overflowLines;
        for(uint32_t i=0;i<out->historyLength;++i)out->history[i]=zornOrdinaryLog26Out2.history[i];
        if(!__atomic_load_n(&zornSBOutGapFlag26[1],__ATOMIC_ACQUIRE) && zornLogPendingLength26Out2 && !zornLogPendingOverflow26Out2)zorn26_sbout2_publish_line(out,zornLogPending26Out2,zornLogPendingLength26Out2,1);
        __atomic_store_n(&zornOrdinaryLogLock26Out2,0u,__ATOMIC_RELEASE);
    }
    out->contention=__atomic_load_n(&zornOrdinaryLog26Out2.contention,__ATOMIC_ACQUIRE);
    out->copyErrors=__atomic_load_n(&zornOrdinaryLog26Out2.copyErrors,__ATOMIC_ACQUIRE);
    out->writes=__atomic_load_n(&zornOrdinaryLog26Out2.writes,__ATOMIC_ACQUIRE);
    out->skipped=__atomic_load_n(&zornOrdinaryLog26Out2.skipped,__ATOMIC_ACQUIRE);
    out->matched=__atomic_load_n(&zornOrdinaryLog26Out2.matched,__ATOMIC_ACQUIRE);
    out->pathErrors=__atomic_load_n(&zornOrdinaryLog26Out2.pathErrors,__ATOMIC_ACQUIRE);
    out->firstError=out->pathErrors?__atomic_load_n(&zornOrdinaryLog26Out2.firstError,__ATOMIC_RELAXED):0;
    out->probes=__atomic_load_n(&zornOrdinaryLog26Out2.probes,__ATOMIC_RELAXED);
}
#endif
