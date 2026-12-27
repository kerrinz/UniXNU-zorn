// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include <string.h>
// Keep the existing one-page/512-byte record. A long error message is explicitly
// a prefix: its original length stays in the numeric header, decoded bytes show
// the retained length. Never truncate the record identity/qualification suffix.
static inline int zorn26_crash_append_message(char *text,uint32_t capacity,int prefixLength,const char *message,uint32_t length) {
    static const char suffix[]="; actual PID1 EL0; GPU off";
    static const char digits[]="0123456789abcdef";
    if(!text || prefixLength<0 || (uint32_t)prefixLength>=capacity || length>127 || (length && !message))return 0;
    uint32_t prefix=(uint32_t)prefixLength;
    if(capacity-prefix<=sizeof(suffix))return 0;
    uint32_t available=capacity-prefix-(uint32_t)sizeof(suffix);
    uint32_t keep=length<available/2?length:available/2;
    if(keep<length)while(keep && (((uint8_t)message[keep]&0xc0)==0x80))--keep;
    char *at=text+prefix;
    if(!keep)*at++='-';
    else for(uint32_t i=0;i<keep;++i){uint8_t byte=(uint8_t)message[i];*at++=digits[byte>>4];*at++=digits[byte&15];}
    memcpy(at,suffix,sizeof(suffix));return 1;
}
