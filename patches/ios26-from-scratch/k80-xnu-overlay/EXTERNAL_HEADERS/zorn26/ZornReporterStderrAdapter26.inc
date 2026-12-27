// Native scalar write result is retained. At most32 extra copies of64 bytes.
static void zorn26_reporter_capture_stderr(uint64_t id,int fd,user_addr_t buf,
    user_size_t requested,user_ssize_t written,int nativeError,int flags) {
    if(fd!=2 || flags || (!nativeError && (written<=0 || (user_size_t)written>requested)))return;
    if(!zorn26_reporter_write_reserve(id))return;
    if(nativeError) {zorn26_reporter_write_commit(id,nativeError,0,0,0,0);return;}
    uint32_t length=(user_size_t)written>64?64:(uint32_t)written;
    uint8_t bytes[64];user_size_t skip=(user_size_t)written-length;
    int error=buf>UINT64_MAX-skip?EFAULT:copyin(buf+skip,bytes,length);
    zorn26_reporter_write_commit(id,0,bytes,length,(uint64_t)written,error);
}
