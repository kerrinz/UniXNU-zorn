// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

namespace ZornMpss {
struct Web {
    // One A lookup. Never follow redirects or accept an unrelated additional record.
    uint8_t question[29]={0,0,1,0,0,1,0,0,0,0,0,0,
        7,'e','x','a','m','p','l','e',3,'c','o','m',0,0,1,0,1};
    void begin(uint16_t id) { question[0]=uint8_t(id>>8); question[1]=uint8_t(id); }
    uint32_t answer(const uint8_t *p,unsigned n) const {
        if (!p || n<sizeof question || n>512 || p[0]!=question[0] || p[1]!=question[1] ||
            (p[2]&0xfa)!=0x80 || (p[3]&15) || p[4] || p[5]!=1 || p[6] || !p[7] ||
            __builtin_memcmp(p+12,question+12,sizeof question-12)) return 0;
        unsigned at=sizeof question;
        if (n-at>=2 && p[at]==0xc0 && p[at+1]==12) at+=2;
        else {
            if (n-at<13 || __builtin_memcmp(p+at,question+12,13)) return 0;
            at+=13;
        }
        if (n-at<14 || p[at] || p[at+1]!=1 || p[at+2] || p[at+3]!=1 ||
            p[at+8] || p[at+9]!=4) return 0;
        const auto *a=p+at+10;
        if (!a[0] || a[0]==10 || a[0]==127 || a[0]>=224 ||
            (a[0]==100 && (a[1]&192)==64) || (a[0]==169 && a[1]==254) ||
            (a[0]==172 && (a[1]&240)==16) || (a[0]==192 && a[1]==168)) return 0;
        return uint32_t(a[0])<<24 | uint32_t(a[1])<<16 | uint32_t(a[2])<<8 | a[3];
    }
    static unsigned response(const uint8_t *p,unsigned n) {
        if (!p || n<13 || __builtin_memcmp(p,"HTTP/1.",7) ||
            (p[7]!='0' && p[7]!='1') || p[8]!=' ' || p[12]!=' ') return 0;
        unsigned status=0;
        for (unsigned i=9;i<12;++i) {
            if (p[i]<'0' || p[i]>'9') return 0;
            status=status*10+(p[i]-'0');
        }
        return status>=100 && status<600 ? status : 0;
    }
};
}
