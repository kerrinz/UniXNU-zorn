// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornUiSceneWire269.h"
// Retained27596words,then16app-tap results/16settled-app CPU values,
// then16list-scroll results/16post-scroll CPU values. No old packet relabel.
struct ZornUiMenuWire276 {
    enum { Words=160,Bytes=672 };
    static unsigned packet(char *out,unsigned cap,const uint32_t (&v)[Words],const uint8_t (&tag)[16]){
        if(!out || cap<Bytes)return 0;
        auto *p=reinterpret_cast<uint8_t *>(out);memcpy(p,"K80UI276",8);memcpy(p+8,tag,16);
        for(unsigned i=0;i<Words;++i)zorn_panic_le236(p,24+4*i,v[i]);
        zorn_panic_le236(p,664,zorn_panic_crc236(p,664));zorn_panic_le236(p,668,276);return Bytes;
    }
};
