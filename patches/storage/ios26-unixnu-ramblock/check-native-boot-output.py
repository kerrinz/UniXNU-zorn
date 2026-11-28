#!/usr/bin/env python3
"""Exercise the actual C write observer and C++ CDC framing under sanitizers."""
import argparse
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
typedef uint64_t user_addr_t;
typedef uint64_t user_size_t;
typedef int64_t user_ssize_t;
struct Uio { unsigned count,user; user_addr_t base[17]; user_size_t size[17]; };
typedef struct Uio *uio_t;
static const char *process="usermanagerd";
static int copyFault;
static void proc_selfname(char *out,unsigned n){snprintf(out,n,"%s",process);}
static int uio_isuserspace(uio_t u){return u->user;}
static int uio_iovcnt(uio_t u){return u->count;}
static int uio_getiov(uio_t u,int i,user_addr_t *a,user_size_t *n){*a=u->base[i];*n=u->size[i];return 0;}
static int copyin(user_addr_t a,void *p,size_t n){if(copyFault)return 1;memcpy(p,(void *)(uintptr_t)a,n);return 0;}
#include "ZornNativeBootOutput26.inc"
static void sample(struct Uio *u,int fd,int64_t accepted,int error) {
 ZornNativeBootWrite26 s;zorn26_boot_output_prepare(fd,u,&s);zorn26_boot_output_finish(&s,accepted,error);
}
void run_checks(void) {
 struct Uio u={2,1,{(uintptr_t)"abc",(uintptr_t)"defghi"},{3,6}};
 process="other";sample(&u,1,5,0);process="usermanagerd";sample(&u,3,5,0);
 u.user=0;sample(&u,1,5,0);assert(!zornBootOutput26[0].output.calls);u.user=1;
 sample(&u,1,5,0);ZornNativeBootOutput26 *p=&zornBootOutput26[0].output;
 assert(p->calls==1 && p->consumed==5 && p->used==5 && !memcmp(p->bytes,"abcde",5));
 sample(&u,2,2,32);assert(p->writeErrors==1 && p->lastError==32 && p->consumed==7 && p->fds==6);
 copyFault=1;sample(&u,2,9,0);copyFault=0;assert(p->copyErrors==1 && p->used==7);
 sample(&u,2,10,0);sample(&u,2,-1,0);assert(p->invalid==2);
 u.count=17;sample(&u,2,0,0);assert(p->invalid==3);u.count=2;
 uint64_t saved=u.base[0];u.base[0]=UINT64_MAX;sample(&u,2,0,0);assert(p->invalid==4);u.base[0]=saved;
 unsigned calls=(unsigned)p->calls;zornBootOutput26[0].gate=1;sample(&u,1,5,0);
 zornBootOutput26[0].gate=0;assert(p->calls==calls && zornBootOutput26[0].dropped==1);
 unsigned char text[4000];for(unsigned i=0;i<sizeof(text);++i)text[i]=(unsigned char)i;
 u.count=1;u.base[0]=(uintptr_t)text;u.size[0]=sizeof(text);sample(&u,1,700,0);
 assert(p->used==512 && p->evicted==195 && !memcmp(p->bytes,text+188,512));
 // One real initializer-sized stream survives multiple writes without eviction.
 process="keybagd";u.size[0]=900;
 for(unsigned i=0;i<3;++i){u.base[0]=(uintptr_t)(text+900*i);sample(&u,1,900,0);}
 u.base[0]=(uintptr_t)(text+2700);u.size[0]=94;sample(&u,1,94,0);
 p=&zornBootOutput26[1].output;
 assert(p->used==2794 && p->consumed==2794 && !p->evicted && !memcmp(p->bytes,text,2794));
 // Per-write truncation remains bounded and explicit; a later stream evicts correctly.
 u.base[0]=(uintptr_t)text;u.size[0]=4000;sample(&u,2,4000,0);
 assert(p->used==3072 && p->evicted==3722 && p->copied==3818);
 assert(!memcmp(p->bytes+2048,text+2976,1024));
 // Exercise the maximum packet width, and both independent actor buffers.
 memset(zornBootOutput26,0,sizeof(zornBootOutput26));
 for(unsigned i=0;i<2;++i){
  process=i?"keybagd":"usermanagerd";
  u.size[0]=1024;
  for(unsigned j=0;j<3;++j){u.base[0]=(uintptr_t)(text+1024*j);sample(&u,1,1024,0);}
  p=&zornBootOutput26[i].output;
  p->calls=p->consumed=p->copied=p->evicted=UINT64_MAX;
  p->fds=p->invalid=p->copyErrors=p->writeErrors=p->lastError=UINT32_MAX;
  zornBootOutput26[i].dropped=UINT32_MAX;
 }
 char small[32];
 assert(!zorn26_native_boot_output_packet(small,sizeof(small),16,1));
 assert(!zorn26_native_boot_output_packet(small,sizeof(small),16,2));
 assert(!zorn26_native_boot_output_packet(small,sizeof(small),16,0));
 // Too-small encoding froze the generation. Simulate later writes before part 1.
 memset(zornBootOutput26,0,sizeof(zornBootOutput26));
}
'''
CPP = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
extern "C" void run_checks();
#include "ZornNativeBootSerial26.inc"
int main(){
 run_checks();char packet[3072];
 const char *tag="0123456789abcdef0123456789abcdef";
 const char *dim="K80 DIM10 ok=1 err=0 old=16383 target=64 got=64 writes=1 reads=15 ack=ffffffff tout=ffffffff uncertain=0\r\n";
 assert(!zorn26_native_boot_serial(packet,3071,16,tag,dim,0));
 for(unsigned part=0;part<2;++part){
  unsigned bytes=zorn26_native_boot_serial(packet,sizeof(packet),UINT32_MAX-1+part,tag,dim,part);
  assert(bytes && bytes<sizeof(packet));fwrite(packet,1,bytes,stdout);
 }
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, required=True)
    out = parser.parse_args().out.resolve()
    out.mkdir(parents=True, exist_ok=False)
    (out / 'capture.c').write_text(C)
    (out / 'serial.cpp').write_text(CPP)
    flags = ['-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-g', '-I', str(HERE)]
    commands = [ ['clang', '-std=c11', *flags, '-c', str(out / 'capture.c'), '-o', str(out / 'capture.o')],
                 ['clang++', '-std=c++17', *flags, str(out / 'serial.cpp'), str(out / 'capture.o'), '-o', str(out / 'check')] ]
    for cmd in commands:
        subprocess.run(cmd, check=True)
    raw = subprocess.check_output([str(out / 'check')])
    (out / 'packet.bin').write_bytes(raw)
    decode = runpy.run_path(str(HERE / 'decode-native-boot-output.py'))['decode']
    tag = '0123456789abcdef0123456789abcdef'
    d = decode(raw, tag)
    assert d['complete'] and d['actors']['usermanagerd']['bytes_hex'] == bytes(i % 256 for i in range(2560, 3072)).hex()
    assert d['actors']['keybagd']['used'] == 3072
    assert d['actors']['keybagd']['bytes_hex'] == bytes(i % 256 for i in range(3072)).hex()
    split = raw.index(b'K80 NBOOT26B ', 1)
    def reframed(second):
        end = second.index(b'K80 NEND26B ')
        body = second[:end]
        value = 2166136261
        for byte in body:
            value = ((value ^ byte) * 16777619) & 0xffffffff
        return raw[:split] + body + f'K80 NEND26B 4294967295 {len(body)} {value:08x}\r\n'.encode()
    # Valid transport checksums must not hide mixed generations or overlapping ranges.
    bad_counter = reframed(raw[split:].replace(b' ffffffffffffffff ', b' fffffffffffffffe ', 1))
    bad_offset = reframed(raw[split:].replace(b'NDATA26B 4294967295 2 1536 ', b'NDATA26B 4294967295 2 1535 '))
    for bad, identity in ((raw[:-1], tag), (raw.replace(b'target=64', b'target=63'), tag),
                          (raw + raw, tag), (raw[:raw.index(b'K80 NBOOT26B ', 1)], tag), (raw, 'f' * 32), (raw.replace(b'NDATA26', b'INVALID'), tag)):
        try:
            decode(bad, identity)
        except ValueError:
            pass
        else:
            raise AssertionError('Damaged, duplicate, or wrong-boot packet accepted')
    for bad in (bad_counter, bad_offset, raw[split:] + raw[:split]):
        try:
            decode(bad, tag)
        except ValueError:
            pass
        else:
            raise AssertionError('Inconsistent, overlapping or reordered fragments accepted')
    report = dict(passed=True, native_build=False, hardware_validated=False, commands=commands,
                  packet_bytes=len(raw), checks=['actor/fd/space exclusion', 'partial iovec native consumption',
                  'native error retained', 'copy fault without partial splice', 'bounds and overflow',
                  'nonblocking writer contention loss', '512/3072-byte actor limits and 1024-byte write sampling', '2794-byte initializer retained', 'frozen snapshot across fragments',
                  'two 3072-byte maximum packets', 'identity, integrity and truncation rejection',
                  'valid-checksum mixed generations and overlapping ranges rejected'],
                  sources={p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in
                           (HERE / 'ZornNativeBootOutput26.inc', HERE / 'ZornNativeBootSerial26.inc')})
    (out / 'result.json').write_text(json.dumps(report, indent=2) + '\n')
    print(json.dumps(report))


if __name__ == '__main__':
    main()
