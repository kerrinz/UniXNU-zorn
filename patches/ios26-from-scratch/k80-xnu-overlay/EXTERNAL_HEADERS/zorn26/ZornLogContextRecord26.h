// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include <stddef.h>
enum { ZornLogContextBytes26=3520, ZornLogContextOffset26=544 };
typedef struct ZornLogContextRecord26 {
    uint8_t magic[8],runId[16];uint32_t length,crc32;
    uint8_t text[ZornLogContextBytes26];
} ZornLogContextRecord26;
#ifdef __cplusplus
static_assert(sizeof(ZornLogContextRecord26)==3552 && ZornLogContextOffset26+sizeof(ZornLogContextRecord26)<=4096,"context fills one existing page");
#else
_Static_assert(sizeof(ZornLogContextRecord26)==3552 && ZornLogContextOffset26+sizeof(ZornLogContextRecord26)<=4096,"context fills one existing page");
#endif
static inline uint32_t zorn26_log_context_crc(const ZornLogContextRecord26 *r) {
    const uint8_t *p=(const uint8_t*)r;uint32_t crc=~0u;
    for(size_t i=0;i<sizeof(*r);++i){crc^=(i>=offsetof(ZornLogContextRecord26,crc32)&&i<offsetof(ZornLogContextRecord26,crc32)+4)?0:p[i];for(unsigned bit=0;bit<8;++bit)crc=(crc>>1)^(0xedb88320u&(0u-(crc&1u)));}return ~crc;
}
static inline int zorn26_log_context_valid(const ZornLogContextRecord26 *r,const uint8_t *id) {
    static const uint8_t magic[8]={'Z','L','G','C','T','X','2','6'};
    if(!r || !id || r->length>ZornLogContextBytes26)return 0;
    for(unsigned i=0;i<8;++i)if(r->magic[i]!=magic[i])return 0;
    for(unsigned i=0;i<16;++i)if(r->runId[i]!=id[i])return 0;
    for(unsigned i=0;i<r->length;++i)if(r->text[i]!='\n' && (r->text[i]<32 || r->text[i]>=127))return 0;
    for(unsigned i=r->length;i<ZornLogContextBytes26;++i)if(r->text[i])return 0;
    return r->crc32==zorn26_log_context_crc(r);
}
static inline int zorn26_log_context_init(ZornLogContextRecord26 *r,const uint8_t *id,const uint8_t *text,uint32_t length) {
    static const uint8_t magic[8]={'Z','L','G','C','T','X','2','6'};
    if(!r || !id || (length&&!text) || length>ZornLogContextBytes26)return 0;
    uint8_t *p=(uint8_t*)r;for(size_t i=0;i<sizeof(*r);++i)p[i]=0;
    for(unsigned i=0;i<8;++i)r->magic[i]=magic[i];for(unsigned i=0;i<16;++i)r->runId[i]=id[i];
    r->length=length;for(unsigned i=0;i<length;++i)r->text[i]=text[i];r->crc32=zorn26_log_context_crc(r);return zorn26_log_context_valid(r,id);
}
