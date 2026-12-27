// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornSerialShot270.h"

// Use the same bounded immutable 104x48 BGRX payload as SHOT270/296.
// Sampling the full-width top half (0, 0, w, h/2) after the Settings context
// menu settles captures the menu across both the textured light-purple widget
// on the left and the dark/icon half on the right, plus the status bar.
struct ZornSerialMenu297 {
    using Shot = ZornSerialShot<104, 48>;
    enum { Bytes=Shot::Bytes, PacketHeader=68 };

private:
    Shot image_;
    uint32_t publication_=0,roi_[4]{};

public:
    bool request(){return image_.request();}
    bool pending()const{
        return __atomic_load_n(&image_.state,__ATOMIC_ACQUIRE)==1 &&
               __atomic_load_n(&publication_,__ATOMIC_ACQUIRE)==0;
    }
    bool ready()const{return __atomic_load_n(&publication_,__ATOMIC_ACQUIRE)==2 && image_.ready();}
    bool capture(const volatile uint32_t *base,uint32_t w,uint32_t h,uint32_t stride,
                 size_t available,const uint32_t (&record)[16]){
        const uintptr_t address=reinterpret_cast<uintptr_t>(base);
        const uint64_t extent=uint64_t(stride)*h;
        if(!base || (address&3u) || w<104 || h<192 || (h&1u) || w>16384 || h>16384 ||
           (stride&3u) || uint64_t(stride)<uint64_t(w)*4 || !extent || extent>available ||
           extent-1>UINTPTR_MAX-address)return false;
        uint32_t empty=0;
        if(!__atomic_compare_exchange_n(&publication_,&empty,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return false;
        const uint32_t rows=h/2;
        roi_[0]=0;roi_[1]=0;roi_[2]=w;roi_[3]=rows;
        const bool ok=image_.capture(base,w,rows,stride,available,record);
        __atomic_store_n(&publication_,ok?2u:0u,__ATOMIC_RELEASE);
        return ok;
    }
    unsigned packet(char *out,unsigned cap,unsigned offset,const uint8_t (&tag)[16])const{
        if(!out || cap>3072 || cap<=PacketHeader || !ready())return 0;
        const unsigned n=image_.packet(out,cap-20,offset,tag);
        if(n<=48)return 0;
        memmove(out+PacketHeader,out+48,n-48);
        memcpy(out,"K80SH297",8);
        auto *p=reinterpret_cast<uint8_t *>(out);
        zorn_panic_le236(p,44,297);
        for(unsigned i=0;i<4;++i)zorn_panic_le236(p,48+4*i,roi_[i]);
        zorn_panic_le236(p,64,zorn_panic_crc236(p,64));
        return n+20;
    }
};
