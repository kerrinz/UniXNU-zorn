#!/usr/bin/env python3
"""Exercise the policy's actual C control flow against local files and injected I/O failures."""
from pathlib import Path
import plistlib
import runpy
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
api = runpy.run_path(str(HERE/'prepare-watchdog-policy.py'))
original = {'com.apple.bootpd': True, 'com.apple.ftp-proxy-embedded': False}
old = plistlib.dumps(original)
new = api['amended_policy'](old)
assert plistlib.loads(new) == dict(original, **{'com.apple.watchdogd': True})
for raw in (b'', b'x'*2049, plistlib.dumps({'x': 1}), plistlib.dumps([]), new):
    try:
        api['amended_policy'](raw)
    except (ValueError, plistlib.InvalidFileException):
        pass
    else:
        raise AssertionError('Invalid policy accepted')

C = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#undef FREAD
#undef FWRITE
#define FREAD 0x10000000
#define FWRITE 0x20000000
#define VREG 1
#define VDIR 2
#define VNODE_LOOKUP_NOFOLLOW 0
#define NULLVP NULL
#define UIO_READ 0
#define UIO_WRITE 1
#define UIO_SYSSPACE 0
#define IO_NOAUTH 0
#define IO_UNIT 0
#define MNT_WAIT 0
#define Z_WAITOK 0
#define KERN_SUCCESS 0
#define VM_MAP_KERNEL_FLAGS_ANYWHERE() 0
typedef int *proc_t;
typedef char *caddr_t;
typedef void *vfs_context_t;
typedef void *vm_map_t;
typedef uintptr_t mach_vm_address_t;
typedef size_t mach_vm_size_t;
struct mount_info {char f_fstypename[16], f_mntonname[64];};
typedef struct mount_info *mount_t;
static struct mount_info mounted = {"hfs", "/private/var"};
struct node { int fd; struct stat st; };
typedef struct node *vnode_t;
struct vnode_attr {unsigned va_uid,va_gid,va_mode,va_nlink;size_t va_data_size;};
#define VATTR_INIT(a) memset(a,0,sizeof(*(a)))
#define VATTR_WANTED(a,b) ((void)(a))
#define VATTR_IS_SUPPORTED(a,b) 1
#define VATTR_SET(a,b,c) ((a)->b=(c))
static int pid=1, armed=1, store_mode=2, read_only, links, handles, fail_write, fail_sync, fail_rename;
static char base[1024];
static const char *real_path(const char *p) {static char out[2048];snprintf(out,sizeof(out),"%s%s",base,p);return out;}
static int vnode_open(const char *p,int flags,int mode,int unused,vnode_t *out,vfs_context_t ctx) {
 (void)unused;(void)ctx;int access=(flags&FWRITE)?O_WRONLY:O_RDONLY;
 int fd=open(real_path(p),(flags&~(FREAD|FWRITE))|access,mode);if(fd<0)return errno;
 vnode_t v=calloc(1,sizeof(*v));assert(v);v->fd=fd;assert(!fstat(fd,&v->st));*out=v;handles++;return 0;
}
static int vnode_lookup(const char *p,int flags,vnode_t *out,vfs_context_t ctx) {(void)flags;return vnode_open(p,FREAD|O_NOFOLLOW,0,0,out,ctx);}
static int vnode_close(vnode_t v,int flags,vfs_context_t ctx) {(void)flags;(void)ctx;int e=close(v->fd)?errno:0;free(v);handles--;return e;}
static void vnode_put(vnode_t v){assert(!vnode_close(v,0,NULL));}
static int vnode_vtype(vnode_t v){return S_ISDIR(v->st.st_mode)?VDIR:S_ISREG(v->st.st_mode)?VREG:0;}
static mount_t vnode_mount(vnode_t v){(void)v;return &mounted;}
static int vfs_isrdonly(mount_t m){(void)m;return read_only;}
static struct mount_info *vfs_statfs(mount_t m){return m;}
static vfs_context_t vfs_context_current(void){return NULL;}
static void *vfs_context_ucred(vfs_context_t c){return c;}
static proc_t vfs_context_proc(vfs_context_t c){(void)c;return &pid;}
static int proc_pid(proc_t p){return *p;}
unsigned native_ufs_store_mode(void){return store_mode;}
bool zorn26_platform_recovery_ready(void){return armed;}
static int vnode_getattr(vnode_t v,struct vnode_attr *a,vfs_context_t c){(void)c;struct stat s;assert(!fstat(v->fd,&s));
 a->va_uid=0;a->va_gid=0;a->va_mode=s.st_mode;a->va_nlink=links?2:s.st_nlink;a->va_data_size=s.st_size;return 0;}
static int vnode_setattr(vnode_t v,struct vnode_attr *a,vfs_context_t c){(void)c;return fchmod(v->fd,a->va_mode)?errno:0;}
static int vn_rdwr(int rw,vnode_t v,char *b,int n,int64_t off,int seg,int flags,void *cred,int *resid,proc_t p){
 (void)seg;(void)flags;(void)cred;(void)p;if(rw==UIO_WRITE&&fail_write)return EIO;
 ssize_t done=rw==UIO_WRITE?pwrite(v->fd,b,n,off):pread(v->fd,b,n,off);if(done<0)return errno;*resid=n-done;return 0;}
static int VNOP_FSYNC(vnode_t v,int wait,vfs_context_t c){(void)wait;(void)c;if(fail_sync)return EIO;return fsync(v->fd)?errno:0;}
static vm_map_t current_map(void){return NULL;}
static size_t vm_map_page_size(vm_map_t m){(void)m;return 16384;}
static int mach_vm_allocate_kernel(vm_map_t m,uintptr_t *p,size_t size,int flags){(void)m;(void)flags;*p=(uintptr_t)calloc(1,size);return *p?0:1;}
static void mach_vm_deallocate_kernel(vm_map_t m,uintptr_t p,size_t size){(void)m;(void)size;free((void*)p);}
static int copyout(const void *a,uintptr_t b,size_t n){memcpy((void*)b,a,n);return 0;}
struct rename_args {uintptr_t from,to;};struct unlink_args {uintptr_t path;};
static int test_rename(proc_t p,struct rename_args *a,int32_t *r){(void)p;(void)r;if(fail_rename)return EIO;
 char from[2048];strcpy(from,real_path((char*)a->from));return rename(from,real_path((char*)a->to))?errno:0;}
static int test_unlink(proc_t p,struct unlink_args *a,int32_t *r){(void)p;(void)r;return unlink(real_path((char*)a->path))?errno:0;}
#define rename test_rename
#define unlink test_unlink
#include "ZornStockWatchdogPolicy26.inc"
#undef rename
#undef unlink
static void reset(void){
 pid=armed=1;store_mode=2;read_only=links=fail_write=fail_sync=fail_rename=0;zorn26PolicyAttempted=0;zorn26PolicyResult=0;
 unlink(real_path(zorn26PolicyPath));unlink(real_path(zorn26PolicyTemporary));
 int fd=open(real_path(zorn26PolicyPath),O_WRONLY|O_CREAT|O_EXCL,0644);assert(fd>=0);
 assert(write(fd,zorn26PolicyBefore,sizeof(zorn26PolicyBefore))==sizeof(zorn26PolicyBefore));assert(!close(fd));
}
static void unchanged(void){assert(!handles);assert(!zorn26_policy_matches(zorn26PolicyPath,zorn26PolicyBefore,sizeof(zorn26PolicyBefore),&mounted,NULL));assert(!handles);}
int main(int argc,char **argv){assert(argc==2);strcpy(base,argv[1]);
 const char *dirs[]={"/private","/private/var","/private/var/db",zorn26PolicyDirectory};
 for(unsigned i=0;i<4;i++)assert(!mkdir(real_path(dirs[i]),0755));
 reset();pid=2;assert(zorn26_stock_watchdog_policy(&pid)==EPERM);unchanged();
 reset();armed=0;assert(zorn26_stock_watchdog_policy(&pid)==EPERM);unchanged();
 reset();store_mode=1;assert(zorn26_stock_watchdog_policy(&pid)==EPERM);unchanged();
 reset();read_only=1;assert(zorn26_stock_watchdog_policy(&pid));read_only=0;unchanged();
 reset();links=1;assert(zorn26_stock_watchdog_policy(&pid));links=0;unchanged();
 reset();assert(!chmod(real_path(zorn26PolicyPath),0666));assert(zorn26_stock_watchdog_policy(&pid));assert(!handles);
 reset();int fd=open(real_path(zorn26PolicyPath),O_WRONLY);assert(fd>=0&&write(fd,"X",1)==1);close(fd);assert(zorn26_stock_watchdog_policy(&pid));assert(!handles);
 reset();unlink(real_path(zorn26PolicyPath));assert(!symlink("/dev/null",real_path(zorn26PolicyPath)));assert(zorn26_stock_watchdog_policy(&pid));assert(!handles);
 reset();fail_write=1;assert(zorn26_stock_watchdog_policy(&pid)==EIO);unchanged();assert(access(real_path(zorn26PolicyTemporary),F_OK));
 reset();fail_sync=1;assert(zorn26_stock_watchdog_policy(&pid)==EIO);unchanged();assert(access(real_path(zorn26PolicyTemporary),F_OK));
 reset();fail_rename=1;assert(zorn26_stock_watchdog_policy(&pid)==EIO);unchanged();assert(access(real_path(zorn26PolicyTemporary),F_OK));
 reset();assert(!zorn26_stock_watchdog_policy(&pid));assert(!handles);
 assert(!zorn26_policy_matches(zorn26PolicyPath,zorn26PolicyAfter,sizeof(zorn26PolicyAfter),&mounted,NULL));
 assert(!zorn26_stock_watchdog_policy(&pid));assert(!handles);
 puts("PASS policy preservation, 16 KiB scratch, atomic replacement, identity guards, failure cleanup and repeat call");
}
'''
with tempfile.TemporaryDirectory(prefix='zorn-watchdog-policy-') as d:
    tmp = Path(d)
    (tmp/'ZornStockWatchdogPolicyInput26.h').write_text(api['header'](dict(before_hex=old.hex(),after_hex=new.hex())))
    (tmp/'ZornStockWatchdogPolicy26.inc').write_bytes((HERE/'ZornStockWatchdogPolicy26.inc').read_bytes())
    (tmp/'test.c').write_text(C)
    subprocess.run(['cc', '-iquote', str(HERE),'-std=c11','-D_DARWIN_C_SOURCE','-Wall','-Wextra','-Werror',str(tmp/'test.c'),'-o',str(tmp/'test')],check=True)
    (tmp/'files').mkdir()
    subprocess.run([str(tmp/'test'),str(tmp/'files')],check=True)
