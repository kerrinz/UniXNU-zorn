// SPDX-License-Identifier: BSD-2-Clause-Patent
#if defined(ARM64_BOARD_CONFIG_ZORN)
static ZornReporterFiles26 zornReporterFiles26;
static uint32_t zornReporterFilesLock26;
int zorn26_reporter_files_note(uint64_t id,uint32_t op,int32_t result) {
    if(op>=4 || !zorn26_reporter_is_target(id))return 0;
    __atomic_fetch_add(&zornReporterFiles26.calls[op],1u,__ATOMIC_RELAXED);
    if(result)__atomic_fetch_add(&zornReporterFiles26.errors[op],1u,__ATOMIC_RELEASE);
    if(!op)return 0; // Readonly opens are counted,never extra filename copies.
    uint32_t n=__atomic_load_n(&zornReporterFiles26.attempts,__ATOMIC_RELAXED);
    if(n>=32)return 0;
    return __atomic_compare_exchange_n(&zornReporterFiles26.attempts,&n,n+1,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED);
}
void zorn26_reporter_files_commit(uint64_t id,uint32_t op,int32_t result,uint32_t flags,int32_t dirfd,int32_t copyStatus,const uint8_t *path,uint32_t length) {
    if(!zorn26_reporter_is_target(id) || !op || op>=4)return;
    if(copyStatus && copyStatus!=ENAMETOOLONG)__atomic_fetch_add(&zornReporterFiles26.copyErrors,1u,__ATOMIC_RELEASE);
    if(length>63 || (length && !path))return;
    uint32_t empty=0;
    if(!__atomic_compare_exchange_n(&zornReporterFilesLock26,&empty,1u,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED)) {
        __atomic_fetch_add(&zornReporterFiles26.contention,1u,__ATOMIC_RELEASE);return;
    }
    ZornReporterFilePath26 sample={0};
    sample.op=op;sample.result=result;sample.flags=flags;sample.dirfd=dirfd;
    sample.copyStatus=copyStatus;sample.length=length;
    for(uint32_t i=0;i<length;++i)sample.path[i]=path[i];
    if(op==1 && !zornReporterFiles26.firstWrite.op)zornReporterFiles26.firstWrite=sample;
    // A heuristic filename category is metadata,not report-generation proof.
    const char *const tokens[]={"/Logs/","SpringBoard",".ips"};int reportLike=0;
    if(op==1 || op==3)for(unsigned k=0;k<3;++k) {
        uint32_t n=0;while(tokens[k][n])++n;
        if(n>length)continue;
        for(uint32_t i=0;i<=length-n;++i) {
            uint32_t j=0;while(j<n && path[i+j]==(uint8_t)tokens[k][j])++j;
            if(j==n){reportLike=1;break;}
        }
    }
    const uint32_t rank=reportLike?(op==3?3u:2u):1u;
    if(rank>zornReporterFiles26.priority || (rank==1 && zornReporterFiles26.priority<=1)) {
        zornReporterFiles26.candidate=sample;zornReporterFiles26.priority=rank;
    }
    __atomic_store_n(&zornReporterFilesLock26,0u,__ATOMIC_RELEASE);
}
void zorn26_reporter_files_snapshot(ZornReporterFiles26 *out) {
    *out=(ZornReporterFiles26){0};
    uint32_t empty=0;
    if(!__atomic_compare_exchange_n(&zornReporterFilesLock26,&empty,1u,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))out->busy=1;
    else {
        out->firstWrite=zornReporterFiles26.firstWrite;out->candidate=zornReporterFiles26.candidate;
        out->priority=zornReporterFiles26.priority;
        __atomic_store_n(&zornReporterFilesLock26,0u,__ATOMIC_RELEASE);
    }
    // Load counters after sample publication so a new retained path cannot be
    // paired with a pre-reservation count during a concurrent checkpoint.
    for(unsigned i=0;i<4;++i) {
        out->errors[i]=__atomic_load_n(&zornReporterFiles26.errors[i],__ATOMIC_ACQUIRE);
        out->calls[i]=__atomic_load_n(&zornReporterFiles26.calls[i],__ATOMIC_RELAXED);
    }
    out->copyErrors=__atomic_load_n(&zornReporterFiles26.copyErrors,__ATOMIC_ACQUIRE);
    out->contention=__atomic_load_n(&zornReporterFiles26.contention,__ATOMIC_ACQUIRE);
    out->attempts=__atomic_load_n(&zornReporterFiles26.attempts,__ATOMIC_RELAXED);
}
#endif
