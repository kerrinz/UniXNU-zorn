#!/usr/bin/env python3
"""Exercise the actual observer, generated wrapper and CDC framing with sanitizers."""
import argparse
import ast
import hashlib
import json
from pathlib import Path
import runpy
import subprocess

HERE = Path(__file__).resolve().parent
C = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef unsigned long u_long;
typedef uint64_t user_addr_t;
typedef void *proc_t;
typedef void *vfs_context_t;
struct vfsstatfs { char f_fstypename[16],f_mntonname[32]; unsigned f_flags; };
struct mount { struct vfsstatfs cached; unsigned flags; };
typedef struct mount *mount_t;
struct vnode { mount_t mount; };
typedef struct vnode *vnode_t;
static mount_t vnode_mount(vnode_t v) { assert(v); return v->mount; }
static const struct vfsstatfs *vfs_statfs(mount_t m) { return &m->cached; }
static uint64_t vfs_flags(mount_t m) { return m->flags; }
static const char *actor = "usermanagerd";
static void proc_selfname(char *out,unsigned n) { snprintf(out,n,"%s",actor); }
/* WRAPPER */
void run_checks(void) {
 // XNU's cached statfs flags are not the mount's current flags.
 struct mount fs={{"hfs","/private/var",0},0x18}; struct vnode v={&fs}; vnode_t vp=&v;
 assert(vfs_flags(&fs)!=vfs_statfs(&fs)->f_flags);
 actor="other"; assert(fsctl_internal(0,&vp,42,9,31,0)==31); assert(!zornFsControl26[0].data.calls);
 actor="usermanagerd"; vp=&v; assert(fsctl_internal(0,&vp,42,9,31,0)==31 && vp==0);
 ZornFsControlData26 *d=&zornFsControl26[0].data;
 assert(d->calls==1 && d->used==1 && d->entries[0].error==31 && d->entries[0].command==42);
 assert(d->entries[0].type==1 && d->entries[0].mount==2 && d->entries[0].flags==0x18);
 vp=&v; assert(fsctl_internal(0,&vp,42,9,31,0)==31); assert(d->used==1 && d->entries[0].count==2);
 vp=&v; assert(fsctl_internal(0,&vp,42,9,0,0)==0); assert(d->used==2 && d->entries[1].error==0);
 zornFsControl26[0].gate=1; vp=&v; assert(fsctl_internal(0,&vp,42,9,31,0)==31);
 zornFsControl26[0].gate=0; assert(d->calls==3 && zornFsControl26[0].drops==1);
 for(unsigned i=0;i<15;++i){vp=&v;assert(fsctl_internal(0,&vp,100+i,9,22,0)==22);}
 assert(d->used==16 && d->overflow==1 && d->calls==18);
 // A later mount change must be sampled again, not retained from statfs.
 memset(zornFsControl26,0,sizeof(zornFsControl26));
 fs.flags=0x89;vp=&v;assert(fsctl_internal(0,&vp,42,9,31,0)==31);
 assert(d->entries[0].flags==0x89 && fs.cached.f_flags==0);
 // Fill both actors with maximum-width records. Backend may drop the vnode.
 memset(zornFsControl26,0,sizeof(zornFsControl26));
 for(unsigned a=0;a<2;++a){
  actor=a?"keybagd":"usermanagerd";
  for(unsigned i=0;i<16;++i){vp=&v;assert(fsctl_internal(0,&vp,UINT64_MAX-i,9,2147483647,0)==2147483647);}
 }
 char small[32]; assert(!zorn26_native_fs_control_packet(small,sizeof(small),17,1));
 assert(!zorn26_native_fs_control_packet(small,sizeof(small),17,2));
 assert(!zorn26_native_fs_control_packet(small,sizeof(small),17,0));
 // A failed small encoding still freezes exactly one generation.
 memset(zornFsControl26,0,sizeof(zornFsControl26));
}
'''
CPP = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
extern "C" void run_checks(void);
#include "ZornNativeFsSerial26.inc"
int main(){
 run_checks(); char out[3072]; const char *tag="0123456789abcdef0123456789abcdef";
 const char *dim="K80 DIM10 ok=1 err=0 old=307 target=30 got=30 writes=1 reads=1 ack=0 tout=0 uncertain=0\r\n";
 assert(!zorn26_native_boot_serial(out,3071,17,tag,dim,0));
 for(unsigned i=0;i<2;++i){unsigned n=zorn26_native_boot_serial(out,sizeof(out),17+i,tag,dim,i);
  assert(n && n<sizeof(out));fwrite(out,1,n,stdout);}
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=False)
    tree = ast.parse((HERE / 'build-writable.py').read_text())
    selected = ast.Module(body=[n for n in tree.body if isinstance(n, ast.FunctionDef)
                               and n.name in ('checked_replace', 'modify_native_fs_control')], type_ignores=[])
    ns = {}
    exec(compile(selected, str(HERE / 'build-writable.py'), 'exec'), ns)
    original = '''static int
fsctl_internal(proc_t p, vnode_t *arg_vp, u_long cmd, user_addr_t udata, u_long options, vfs_context_t ctx)
{
    (void)p; (void)cmd; (void)ctx; assert(udata == 9);
    *arg_vp = NULL; return (int)options;
}
/* ARGSUSED */
int
fsctl(proc_t p, void *uap) { (void)p; (void)uap; return 0; }
'''
    wrapper = ns['modify_native_fs_control'](original, 'ZornNativeFsControl26.inc')
    for broken in (original.replace('static int', 'static void'), wrapper, original + original):
        try:
            ns['modify_native_fs_control'](broken, 'ZornNativeFsControl26.inc')
        except ValueError:
            pass
        else:
            raise AssertionError('Drifted or already patched source accepted')
    (out / 'check.c').write_text(C.replace('/* WRAPPER */', wrapper))
    (out / 'serial.cpp').write_text(CPP)
    flags = ['-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-g', '-I', str(HERE)]
    commands = [['clang', '-std=c11', *flags, '-c', str(out / 'check.c'), '-o', str(out / 'check.o')],
                ['clang++', '-std=c++17', *flags, str(out / 'serial.cpp'), str(out / 'check.o'), '-o', str(out / 'check')]]
    for cmd in commands:
        subprocess.run(cmd, check=True)
    raw = subprocess.check_output([str(out / 'check')])
    (out / 'packets.bin').write_bytes(raw)
    decode = runpy.run_path(str(HERE / 'decode-native-fs-control.py'))['decode']
    tag = '0123456789abcdef0123456789abcdef'
    result = decode(raw, tag)
    for a in result['actors'].values():
        assert a['calls'] == 16 and a['used'] == 16 and not a['sample_loss']
        assert [e['command'] for e in a['records']] == [(1 << 64) - 1 - i for i in range(16)]
        assert all(e['errno'] == 2147483647 and e['mount'] == '/private/var' for e in a['records'])
    split = raw.index(b'K80 FSC26 ', 1)
    def reframe(second):
        body = second[:second.index(b'K80 FCEND26 ')]
        h = 2166136261
        for b in body:
            h = ((h ^ b) * 16777619) & 0xffffffff
        return raw[:split] + body + f'K80 FCEND26 18 {len(body)} {h:08x}\r\n'.encode()
    bad_count = reframe(raw[split:].replace(b'FCMETA26 18 1 0 0 10 0 16', b'FCMETA26 18 1 0 0 11 0 16'))
    bad_index = reframe(raw[split:].replace(b'FCALL26 18 1 8 ', b'FCALL26 18 1 7 '))
    for data, identity in ((raw[:-1],tag),(raw+raw,tag),(raw[:split],tag),(raw,'f'*32),
                           (raw[split:]+raw[:split],tag),(raw.replace(b'got=30',b'got=31'),tag),
                           (bad_count,tag),(bad_index,tag)):
        try:
            decode(data, identity)
        except ValueError:
            pass
        else:
            raise AssertionError('Invalid transmission accepted')
    result = dict(passed=True, commands=commands, packet_bytes=result['packet_bytes'],
        checks=['native errno and arguments unchanged', 'vnode dropped by backend', 'actor exclusion',
                'live mount flags differ from cached statfs and are resampled',
                'success/error distinction', 'duplicate accounting', 'bounded overflow', 'nonblocking contention',
                'frozen fragments', 'source drift rejection', 'maximum field widths',
                'missing/corrupt/mixed/reordered fragments rejected'],
        sources={p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in
                 (HERE/'build-writable.py',HERE/'ZornNativeFsControl26.inc',HERE/'ZornNativeFsSerial26.inc',
                  HERE/'decode-native-fs-control.py')}, native_build=False, hardware_validated=False)
    (out/'result.json').write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps(result))


if __name__ == '__main__':
    main()
