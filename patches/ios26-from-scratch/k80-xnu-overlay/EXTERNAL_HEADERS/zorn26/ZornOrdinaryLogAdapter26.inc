// SPDX-License-Identifier: BSD-2-Clause-Patent
// The fileproc remains held by the original write caller. No saved file/task/vnode
// pointer,descriptor tracking,allocation,IPC payload or general memory reader.
typedef struct ZornLogWrite26 {uint64_t id;user_addr_t base[4];user_size_t size[4];uint32_t count,armed;} ZornLogWrite26;
static int zorn26_log_exact_path(const char *s) {
    static const char *const paths[]={"/var/mobile/Library/Logs/AppleSupport/general.log","/private/var/mobile/Library/Logs/AppleSupport/general.log"};
    for(unsigned k=0;k<2;++k){unsigned i=0;while(paths[k][i] && s[i]==paths[k][i])++i;if(!paths[k][i] && !s[i])return 1;}return 0;
}
static void zorn26_log_prepare(vfs_context_t ctx,struct fileproc *fp,uio_t uio,ZornLogWrite26 *out) {
    *out=(ZornLogWrite26){0};
#if defined(ARM64_BOARD_CONFIG_ZORN)
    if(!uio_isuserspace(uio) || fp->f_type!=DTYPE_VNODE)return;
    uint64_t id=proc_uniqueid(vfs_context_proc(ctx));if(!zorn26_log_reserve(id))return;
    vnode_t vp=(vnode_t)fp_get_data(fp);int error=vnode_getwithref(vp);
    if(error){zorn26_log_path_result(id,error,0);return;}
    char path[128]={0};int capacity=sizeof(path);error=vn_getpath(vp,path,&capacity);
    int matched=!error && capacity>0 && capacity<=(int)sizeof(path) && path[sizeof(path)-1]==0 && zorn26_log_exact_path(path);
    (void)vnode_put(vp);zorn26_log_path_result(id,error,matched);if(!matched)return;
    int count=uio_iovcnt(uio);if(count<1 || count>4){zorn26_log_skip(id);return;}
    for(int i=0;i<count;++i) {
        if(uio_getiov(uio,i,&out->base[i],&out->size[i]) || out->base[i]>UINT64_MAX-out->size[i]){zorn26_log_skip(id);return;}
    }
    out->id=id;out->count=count;out->armed=1;
#else
    (void)ctx;(void)fp;(void)uio;
#endif
}
static void zorn26_log_finish(const ZornLogWrite26 *s,user_ssize_t accepted,int nativeError) {
#if defined(ARM64_BOARD_CONFIG_ZORN)
    if(!s->armed || nativeError || accepted<=0)return;
    uint64_t total=0;for(uint32_t i=0;i<s->count;++i){if(UINT64_MAX-total<s->size[i]){zorn26_log_skip(s->id);return;}total+=s->size[i];}
    if((uint64_t)accepted>total){zorn26_log_skip(s->id);return;}
    uint64_t skip=(uint64_t)accepted>512?(uint64_t)accepted-512:0,remaining=(uint64_t)accepted;uint32_t used=0;uint8_t bytes[512];int error=0;
    for(uint32_t i=0;i<s->count && remaining;++i) {
        uint64_t n=s->size[i]<remaining?s->size[i]:remaining;remaining-=n;
        if(skip>=n){skip-=n;continue;}uint64_t at=skip;skip=0;uint64_t copy=n-at;
        if(copy>sizeof(bytes)-used){zorn26_log_skip(s->id);return;}
        error=copyin(s->base[i]+at,bytes+used,(size_t)copy);if(error)break;used+=(uint32_t)copy;
    }
    zorn26_log_commit(s->id,bytes,used,(uint64_t)accepted,error);
#else
    (void)s;(void)accepted;(void)nativeError;
#endif
}
