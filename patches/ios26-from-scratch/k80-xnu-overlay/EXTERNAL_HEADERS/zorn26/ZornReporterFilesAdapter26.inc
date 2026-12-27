#if defined(ARM64_BOARD_CONFIG_ZORN)
#include "ZornLSDVfsAdapter26.inc"
#endif
#include "ZornOSFiles26.h"
#include "ZornOSFilesAdapter26.inc"
// Ordinary syscall pathname metadata only;never file contents. Original errno
// is passed by value and always returned,including filename-copy failure.
static int zorn26_reporter_file_return(uint64_t id,uint32_t op,user_addr_t path,
    int userSpace,uint32_t flags,int32_t dirfd,int nativeResult) {
#if defined(ARM64_BOARD_CONFIG_ZORN)
    zorn26_lsd_vfs_note(id, op, path, userSpace, nativeResult);
    if(userSpace && zorn26_reporter_files_note(id,op,nativeResult)) {
        char bytes[64]={0};size_t copied=0;
        int status=copyinstr(path,bytes,sizeof(bytes),&copied);
        bytes[sizeof(bytes)-1]=0;
        uint32_t length=0;
        if(!status || status==ENAMETOOLONG)while(length<63 && bytes[length])++length;
        zorn26_reporter_files_commit(id,op,nativeResult,flags,dirfd,status,(const uint8_t *)bytes,length);
    }
#endif
    zorn26_osfiles_capture(id,op,path,userSpace,flags,dirfd,nativeResult);
    return nativeResult;
}
