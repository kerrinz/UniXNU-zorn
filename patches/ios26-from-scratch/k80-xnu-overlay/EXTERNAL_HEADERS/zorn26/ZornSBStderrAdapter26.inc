// Ordinary stderr diagnostics observer. Native write result always preserved.
static void zorn26_sb_capture_stderr(uint64_t identity,int fd,user_addr_t buf,
    user_size_t requested,user_ssize_t written,int nativeError,int flags) {
    if(fd!=2 || nativeError || flags || written<=0 || (user_size_t)written>requested)return;
    if(!zorn26_sb_stderr_reserve(identity))return;
    uint32_t length=(user_size_t)written>48?48:(uint32_t)written;
    uint8_t bytes[48];
    user_size_t skip=(user_size_t)written-length;
    int error=buf>UINT64_MAX-skip?EFAULT:copyin(buf+skip,bytes,length);
    zorn26_sb_stderr_commit(identity,bytes,length,(uint64_t)written,error);
}
