// SPDX-License-Identifier: BSD-2-Clause-Patent
// Ordinary successful POSIX fd1/fd2 output only;ephemeral current-write UIO
// metadata,never saved globally. No file contents or IPC/socket payload reader.
typedef struct ZornSBOutWrite26 {uint64_t id;user_addr_t base[16];user_size_t size[16];uint32_t count,fd,armed,skipReason;int32_t seenIov,fileType;} ZornSBOutWrite26;
typedef struct ZornSBOutScope26 {uint64_t id;int fd;ZornSBOutWrite26 write;} ZornSBOutScope26;
static void zorn26_sbout_prepare(uint64_t id,int fd,struct fileproc *fp,uio_t uio,int flags,ZornSBOutWrite26 *out){
    *out=(ZornSBOutWrite26){0};
#if defined(ARM64_BOARD_CONFIG_ZORN)
    if(flags||!uio_isuserspace(uio)||!zorn26_sbout_reserve(id,fd))return;out->id=id;out->fd=fd;int count=uio_iovcnt(uio);out->seenIov=count;out->fileType=fp->f_type;zorn26_sbout_iov_seen(id,fd,count);if(fp->f_type!=DTYPE_VNODE&&fp->f_type!=DTYPE_PIPE){out->skipReason=1;zorn26_sbout_skip(id,fd,1);return;}
    if(count<1||count>16){out->skipReason=2;zorn26_sbout_skip(id,fd,2);return;}if(count>1)zorn26_sbout_multi(id,fd);
    for(int i=0;i<count;++i){if(uio_getiov(uio,i,&out->base[i],&out->size[i])){out->skipReason=3;zorn26_sbout_skip(id,fd,3);return;}if(out->base[i]>UINT64_MAX-out->size[i]){out->skipReason=4;zorn26_sbout_skip(id,fd,4);return;}}
    out->count=count;out->armed=1;
#else
    (void)id;(void)fd;(void)fp;(void)uio;(void)flags;
#endif
}
static void zorn26_sbout_finish(const ZornSBOutWrite26 *s,user_ssize_t accepted,int error){
#if defined(ARM64_BOARD_CONFIG_ZORN)
    if(!s->id||!zorn26_sbout_target_active(s->id))return;if(s->skipReason)zorn26_sbout_meta_end(s->id,(int)s->fd,s->skipReason,s->seenIov,s->fileType,(int64_t)accepted,error);zorn26_sbout_result(s->id,(int)s->fd,error,(int64_t)accepted,s->armed);if(!s->armed||error||accepted<=0)return;
    uint64_t total=0;for(uint32_t i=0;i<s->count;++i){if(UINT64_MAX-total<s->size[i]){zorn26_sbout_invalid(s->id,(int)s->fd);return;}total+=s->size[i];}
    if((uint64_t)accepted>total){zorn26_sbout_invalid(s->id,(int)s->fd);return;}
    uint64_t skip=(uint64_t)accepted>512?(uint64_t)accepted-512:0,remaining=(uint64_t)accepted;uint32_t used=0;uint8_t bytes[512];int copiedError=0;
    for(uint32_t i=0;i<s->count&&remaining;++i){uint64_t n=s->size[i]<remaining?s->size[i]:remaining;remaining-=n;if(skip>=n){skip-=n;continue;}uint64_t at=skip;skip=0;uint64_t copy=n-at;if(copy>sizeof(bytes)-used){zorn26_sbout_invalid(s->id,(int)s->fd);return;}copiedError=copyin(s->base[i]+at,bytes+used,(size_t)copy);if(copiedError)break;used+=(uint32_t)copy;}
    zorn26_sbout_commit(s->id,(int)s->fd,bytes,used,(uint64_t)accepted,copiedError);
#else
    (void)s;(void)accepted;(void)error;
#endif
}
