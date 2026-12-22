// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../drivers/ZornAudio/ZornMpssWeb.h"
#include <cassert>
#include <initializer_list>
#include <cstring>
int main() {
    ZornMpss::Web web;
    web.begin(0x1042);
    uint8_t reply[45]={};
    memcpy(reply,web.question,sizeof web.question);
    reply[2]=0x81;
    reply[3]=0x80;
    reply[7]=1;
    const uint8_t rr[]={0xc0,12,0,1,0,1,0,0,0,60,0,4,93,184,216,34};
    memcpy(reply+29,rr,sizeof rr);
    for (unsigned n=0;n<sizeof reply;++n) assert(!web.answer(reply,n));
    assert(web.answer(reply,sizeof reply)==0x5db8d822);
    for (unsigned offset : {0u,1u,12u,30u,32u,34u,40u}) {
        reply[offset]^=1;
        assert(!web.answer(reply,sizeof reply));
        reply[offset]^=1;
    }
    reply[41]=127;
    assert(!web.answer(reply,sizeof reply));
    const uint8_t ok[]="HTTP/1.1 200 OK\r\n\r\nX";
    assert(web.response(ok,sizeof ok)==200);
    assert(!web.response(ok,12));
    assert(!web.response(ok+1,sizeof ok-1));
}
