// SPDX-License-Identifier: BSD-2-Clause-Patent
// Reuses public XNU KCData iterators on the already-owned exit reason.
// Other item contents are never read;no task/user memory reader or saved pointer.
static void zorn26_sb_reason_capture(uint64_t id,os_reason_t reason){
#if defined(ARM64_BOARD_CONFIG_ZORN)
    if(!zorn26_sb_reason_begin(id))return;
    if(reason==OS_REASON_NULL){zorn26_sb_reason_finish(1,0,0,0);return;}
    if(!reason->osr_kcd_buf||!reason->osr_bufsize){zorn26_sb_reason_finish(2,0,0,0);return;}
    if(reason->osr_bufsize>OS_REASON_BUFFER_MAX_SIZE){zorn26_sb_reason_finish(3,0,0,0);return;}
    kcdata_iter_t iter=kcdata_iter(reason->osr_kcd_buf,reason->osr_bufsize);
    if(!kcdata_iter_valid(iter)||kcdata_iter_type(iter)!=KCDATA_BUFFER_BEGIN_OS_REASON){zorn26_sb_reason_finish(3,0,0,0);return;}
    for(uint32_t items=1;items<=32;++items){
        if(!kcdata_iter_valid(iter)||kcdata_iter_type(iter)==KCDATA_TYPE_BUFFER_END){zorn26_sb_reason_finish(4,items,0,0);return;}
        if(kcdata_iter_type(iter)==EXIT_REASON_USER_DESC){
            uint32_t size=kcdata_iter_size(iter);if(!size||size>EXIT_REASON_USER_DESC_MAX_LEN){zorn26_sb_reason_finish(6,items,0,0);return;}
            const uint8_t *p=(const uint8_t*)kcdata_iter_payload(iter);uint32_t n=0;while(n<size&&n<512&&p[n])++n;
            if(n==size||n==512){zorn26_sb_reason_finish(7,items,0,0);return;}
            zorn26_sb_reason_finish(8,items,p,n);return;
        }
        iter=kcdata_iter_next(iter);
    }
    zorn26_sb_reason_finish(5,32,0,0);
#else
    (void)id;(void)reason;
#endif
}
