// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
namespace ZornMpss {
// Like Hakios cell.c, adapt one point-to-point WDS session to Darwin's
// Ethernet DHCP client. No NAT, forwarding between interfaces or public DNS.
struct CellLease {
    static constexpr uint8_t host[6]={2,0x80,0x26,0x55,0,1};
    static constexpr uint8_t peer[6]={2,0x80,0x26,0x55,0,2};
    uint32_t ip,router,mask,dns,mtu;
    static unsigned u16(const uint8_t *p) { return p[0]*256u+p[1]; }
    static uint32_t u32(const uint8_t *p) { return u16(p)<<16|u16(p+2); }
    static void put(uint8_t *p,unsigned x) { p[0]=uint8_t(x>>8); p[1]=uint8_t(x); }
    static void word(uint8_t *p,uint32_t x) { put(p,x>>16); put(p+2,x); }
    static unsigned sum(const uint8_t *p) {
        unsigned v=0;
        for (unsigned i=0;i<20;i+=2) v+=u16(p+i);
        while (v>>16) v=(v&65535)+(v>>16);
        return (~v)&65535;
    }
    bool setup(uint32_t addr,uint32_t gw,uint32_t subnet,uint32_t resolver,unsigned size) {
        *this={};
        if (!addr || !resolver || !gw || resolver==addr || size<576 || size>1500) return false;
        ip=addr; dns=resolver; mtu=size;
        // Use the smallest usable subnet containing the point-to-point pair.
        // A /32 or off-link WDS peer needs a local next hop for ARP.
        for (uint32_t m=0xfffffffcu;m>=0xffffff00u;m<<=1) {
            if ((ip&~m)==0 || (ip&~m)==~m) continue;
            mask=m;
            // WDS can advertise its peer as DNS. Keep that address
            // routable via a distinct local next hop, widening if needed.
            router=(ip&m)+1;
            while (router==ip || router==dns) ++router;
            if (router==(ip|~m)) { router=0; continue; }
            if (gw!=ip && gw!=dns && (gw&m)==(ip&m) && (gw&~m) && (gw&~m)!=~m) {
                router=gw;
                break;
            }
            if (m<=subnet || ((ip^gw)&0xffffff00u)) break;
        }
        return router && router!=dns;
    }
    static void envelope(uint8_t *out,unsigned type) {
        __builtin_memcpy(out,host,6);
        __builtin_memcpy(out+6,peer,6);
        put(out+12,type);
    }
    unsigned answer(const uint8_t *f,unsigned n,uint8_t (&out)[342]) const {
        if (n<14 || __builtin_memcmp(f+6,host,6)) return 0;
        if (u16(f+12)==0x806) {
            if (n<42 || u32(f+14)!=0x00010800 || u32(f+18)!=0x06040001 ||
                __builtin_memcmp(f+22,host,6) || u32(f+38)==ip ||
                (u32(f+28) && u32(f+28)!=ip) || (u32(f+38)&mask)!=(ip&mask)) return 0;
            envelope(out,0x806);
            __builtin_memcpy(out+14,f+14,8);
            out[21]=2;
            __builtin_memcpy(out+22,peer,6);
            __builtin_memcpy(out+28,f+38,4);
            __builtin_memcpy(out+32,f+22,10);
            return 42;
        }
        if (n<282 || u16(f+12)!=0x800 || f[14]!=0x45 || f[23]!=17 ||
            (u16(f+20)&0x3fff) || (u32(f+30)!=router && u32(f+30)!=UINT32_MAX) ||
            u16(f+34)!=68 || u16(f+36)!=67) return 0;
        const unsigned len=u16(f+38);
        const auto *b=f+42;
        if (len<248 || len+20!=u16(f+16) || len+34>n || b[0]!=1 || b[1]!=1 || b[2]!=6 ||
            u32(b+236)!=0x63825363 || __builtin_memcmp(b+28,host,6)) return 0;
        unsigned kind=0,requested=u32(b+12);
        for (unsigned i=240;i<len-8;) {
            unsigned tag=b[i++];
            if (tag==255) break;
            if (!tag) continue;
            if (i>=len-8) return 0;
            unsigned sz=b[i++];
            if (sz>len-8-i) return 0;
            if (tag==53 && sz==1) kind=b[i];
            if (tag==50 && sz==4) requested=u32(b+i);
            if (tag==54 && (sz!=4 || u32(b+i)!=router)) return 0;
            i+=sz;
        }
        if (kind!=1 && kind!=3) return 0;
        const uint8_t type=kind==1 ? 2 : requested && requested!=ip ? 6 : 5;
        __builtin_memset(out,0,sizeof out);
        envelope(out,0x800);
        auto *h=out+14;
        h[0]=0x45; put(h+2,328); h[8]=64; h[9]=17;
        word(h+12,router); word(h+16,UINT32_MAX); put(h+10,sum(h));
        put(h+20,67); put(h+22,68); put(h+24,308);
        auto *r=h+28;
        r[0]=2; r[1]=1; r[2]=6;
        __builtin_memcpy(r+4,b+4,4);
        __builtin_memcpy(r+10,b+10,2);
        __builtin_memcpy(r+28,host,6);
        word(r+236,0x63825363);
        auto *o=r+240;
        auto option=[&](uint8_t tag,unsigned x) {
            *o++=tag; *o++=4; word(o,x); o+=4;
        };
        *o++=53; *o++=1; *o++=type;
        option(54,router);
        if (type!=6) {
            word(r+16,ip);
            word(r+20,router);
            option(51,600); option(1,mask); option(3,router); option(6,dns);
            *o++=26; *o++=2; put(o,mtu); o+=2;
        }
        *o=255;
        return sizeof out;
    }
};
}
