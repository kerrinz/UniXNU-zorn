#!/usr/bin/env python3
"""Exercise the actual top-level bundle traversal with incomplete 23G90 VFS listings."""
from pathlib import Path
import subprocess
import tempfile

SOURCE = Path(__file__).with_name('ZornNativeStagedApps26.inc')


def main():
    body = SOURCE.read_text()
    catalog = body[body.index('#ifndef ZORN_NATIVE_STAGING_PAIR'):body.index('volatile int native_staged_apps_stage')]
    walk = body[body.index('struct native_staged_apps_pending {'):body.index('/* Copies the tree below SOURCE')]
    with tempfile.TemporaryDirectory() as temp:
        src = Path(temp)/'walk.cpp'
        src.write_text(r'''
#include <cassert>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <sys/types.h>
#include <vector>
using proc_t=int; using vnode_t=int; using vfs_context_t=int; using uio_t=int;
enum { FREAD, UIO_SYSSPACE, UIO_READ, VNODE_READDIR_EXTENDED, VNODE_LOOKUP_NOFOLLOW=1,
       VNODE_LOOKUP_NOCROSSMOUNT=2, NULLVP=0, VDIR=1, VREG=2 };
struct direntry { uint64_t d_ino; uint16_t d_reclen; char d_name[96]; };
struct vnode_attr { unsigned va_mode; };
#define VATTR_INIT(x) ((x)->va_mode=0755)
#define VATTR_WANTED(x,y) ((void)0)
#define VATTR_IS_SUPPORTED(x,y) true
int native_staged_apps_failed, native_staged_apps_error, native_staged_apps_dirs;
int native_staged_apps_files, native_staged_apps_mib; uint64_t native_staged_apps_bytes;
void native_staged_apps_fail(int error) { ++native_staged_apps_failed; native_staged_apps_error=error; }
std::vector<std::string> names;
int misclassified=-1;
uint8_t *data; size_t space,used;
int VNOP_OPEN(int,int,int){return 0;} int VNOP_CLOSE(int,int,int){return 0;}
int uio_create(int,off_t,int,int){return 1;}
void uio_addiov(int,uintptr_t p,size_t n){data=(uint8_t*)p;space=n;used=0;}
int vnode_readdir64(int,int,int,int *eof,int *count,int) {
    for(const auto &name : names) {
        direntry entry={1,sizeof(direntry),{}};
        assert(used+sizeof(entry)<=space && name.size()<sizeof(entry.d_name));
        strcpy(entry.d_name,name.c_str());memcpy(data+used,&entry,sizeof(entry));used+=sizeof(entry);
    }
    *eof=1;*count=(int)names.size();return 0;
}
size_t uio_resid(int){return space-used;} off_t uio_offset(int){return used;} void uio_free(int){}
int vnode_lookupat(const char *name,int,int *out,int,int) {
    for(size_t i=0;i<names.size();++i) if(names[i]==name){*out=int(i)+1;return 0;}return ENOENT;
}
int vnode_getattr(int,vnode_attr*,int){return 0;} int vnode_vtype(int v){return v==misclassified?VREG:VDIR;}
void vnode_put(int){} int native_staged_apps_mkdir(int,uintptr_t,const char*){return 0;}
int native_staged_apps_file(int,const char*,int,uint8_t*,uint32_t,int){return 0;}
''' + catalog + walk + r'''
void run(bool top=true) {
    char path[256]="/private/var/staged_system_apps";
    const size_t rel=strlen(path)+1;
    if(!top) strcat(path,"/Weather.app");
    char pool[8192];uint32_t stack[128];uint8_t entries[8192],buffer[1];
    native_staged_apps_pending pending={pool,stack,0,0};
    native_staged_apps_failed=native_staged_apps_error=native_staged_apps_dirs=native_staged_apps_files=0;
    native_staged_apps_dir(1,0,1,path,sizeof(path),rel,&pending,entries,sizeof(entries),buffer,1,0);
}
int main() {
    names.assign(zorn26StagedBundles,zorn26StagedBundles+ZORN_STAGING_BUNDLE_COUNT);
#ifdef ZORN_NATIVE_STAGING_PAIR
    assert(names.size()==2 && names[0]=="Calculator.app" && names[1]=="Weather.app");
    assert(strstr(native_staged_apps_marker,"staged-pair"));
#else
    assert(names.size()==50 && strstr(native_staged_apps_marker,"staged-apps"));
#endif
    names.push_back("Unexpected.app");run();
    assert(!native_staged_apps_failed && native_staged_apps_dirs==ZORN_STAGING_BUNDLE_COUNT);
    names.erase(names.begin());run();assert(native_staged_apps_error==ENOENT);
    names.insert(names.begin(),zorn26StagedBundles[0]);misclassified=1;run();
    assert(native_staged_apps_error==ENOTDIR && !native_staged_apps_files);
    names={"Assets.car"};misclassified=1;run(false);
    assert(!native_staged_apps_failed && native_staged_apps_files==1);
}
''')
        for extra in ([], ['-DZORN_NATIVE_STAGING_PAIR=1']):
            exe = Path(temp)/'check'
            subprocess.run(['xcrun','clang++','-std=c++17','-fsanitize=address,undefined',*extra,
                            str(src),'-o',str(exe)],check=True)
            subprocess.run([str(exe)],check=True)
        start = body.index('static int\nzorn26_commit_staged_apps(')
        end = body.index('static int\nzorn26_native_staged_prepare(', start)
        (Path(temp) / 'staging-commit.inc').write_text(body[start:end])
        for flags in ([], ['-DZORN_RETAINED_APFS_DATA=1']):
            exe = Path(temp) / 'check-commit'
            subprocess.run(['xcrun', 'clang', '-std=c11', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', *flags, '-I', temp,
                            SOURCE.with_name('check-staging-commit.c'), '-o', exe], check=True)
            subprocess.run([exe], check=True)
    print('PASS complete, missing and non-directory bundles in both scopes; nested regular file accepted')


if __name__ == '__main__':
    main()
