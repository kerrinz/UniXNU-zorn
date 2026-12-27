// SPDX-License-Identifier: BSD-2-Clause-Patent
// Filename metadata only after native syscall return,no file contents.
static void zorn26_osfiles_capture(uint64_t id,uint32_t op,user_addr_t path,int userSpace,uint32_t flags,int32_t dirfd,int nativeResult) {
#if defined(ARM64_BOARD_CONFIG_ZORN)
    uint32_t token=userSpace?zorn26_osfiles_note(id,op,nativeResult):0;
    if(token){char bytes[128]={0};size_t copied=0;int status=copyinstr(path,bytes,sizeof(bytes),&copied);bytes[127]=0;uint32_t length=0;if(!status||status==ENAMETOOLONG)while(length<127&&bytes[length])++length;zorn26_osfiles_commit(id,token,op,nativeResult,flags,dirfd,status,(const uint8_t*)bytes,length);}
#else
    (void)id;(void)op;(void)path;(void)userSpace;(void)flags;(void)dirfd;(void)nativeResult;
#endif
}
