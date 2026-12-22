// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../drivers/ZornAudio/ZornMpssTftp.h"
#include <cstring>
#include <cassert>
using ZornMpss::Tftp;
int main() {
    static Tftp server;
    static uint8_t ram[Tftp::limit], result[8000];
    server.ram=ram;
    server.firmware=[](const char *path,uint32_t off,uint8_t *dst,uint32_t count,uint32_t *size) {
        assert(!strcmp(path,"image/modem_pr/so/config.mbn"));
        if (size) *size=8000;
        assert(off+count<=8000);
        for (unsigned j=0;j<count;++j) dst[j]=uint8_t((off+j)/256);
        return true;
    };
    unsigned port=0,length=0;
    auto send=[&](unsigned p,const uint8_t *b,unsigned n) {
        port=p;length=n;memcpy(result,b,n);return true;
    };
    auto request=[&](const char *s,unsigned n) {
        return server.handle(0x4005,45,reinterpret_cast<const uint8_t *>(s),n,send);
    };
    const char wr[]="\0\2/readwrite/mcfg.tmp\0octet\0blksize\0" "4000\0wsize\0" "10";
    assert(request(wr,sizeof wr) && Tftp::port(port) && result[1]==6);
    const uint8_t payload[]={0,3,0,1,5,6,7};
    assert(!server.handle(port,46,payload,sizeof payload,send));
    assert(server.handle(port,45,payload,sizeof payload,send) && result[1]==4 && server.files[0].used==3);
    assert(server.handle(port,45,payload,sizeof payload,send) && server.files[0].used==3);
    const char aux[]="\0\2/only/tmp.cfg\0octet";
    assert(request(aux,sizeof aux) && result[1]==4);
    assert(server.handle(port,45,payload,5,send) && server.files[1].used==1);
    const char rd[]="\0\1/readwrite/mcfg.tmp\0octet\0tsize\0" "0";
    assert(request(rd,sizeof rd) && result[1]==6);
    uint8_t ack[]={0,4,0,0};
    assert(server.handle(port,45,ack,4,send) && length==7 && !memcmp(result,payload,7));
    ack[3]=1;
    assert(server.handle(port,45,ack,4,send) && server.finished==3);
    const char fw[]="\0\1/readonly/firmware/image/modem_pr/so/config.mbn\0octet\0blksize\0" "7680";
    assert(request(fw,sizeof fw) && result[1]==6);
    ack[3]=0;
    assert(server.handle(port,45,ack,4,send) && length==7684 && result[3]==1);
    ack[3]=1;
    assert(server.handle(port,45,ack,4,send) && length==324 && result[3]==2);
    ack[3]=2;
    assert(server.handle(port,45,ack,4,send) && server.finished==4);
    assert(server.blocks==2 && server.fills==1 && result[4]==30 && result[323]==31);
    const unsigned oldPort=port;
    const char partial[]="\0\1/readonly/firmware/image/modem_pr/so/config.mbn\0octet\0seek\0" "256\0rsize\0" "20";
    assert(request(partial,sizeof partial) && result[1]==6);
    ack[3]=0;
    assert(oldPort!=port && !server.handle(oldPort,45,ack,4,send));
    assert(server.handle(port,45,ack,4,send) && length==24 && result[4]==1);
    assert(server.fills==2 && server.aheadLength==20);
    const uint8_t end[]={0,5,0,9,0};
    assert(server.handle(port,45,end,sizeof end,send) && server.peerEnds==1);
    const char win[]="\0\1/readonly/firmware/image/modem_pr/so/config.mbn\0octet\0blksize\0" "1500\0wsize\0" "8";
    assert(request(win,sizeof win) && result[1]==6);
    ack[3]=0;
    assert(server.handle(port,45,ack,4,send) && result[3]==4 && length==1504);
    ack[3]=1;
    assert(server.handle(port,45,ack,4,send) && result[3]==5 && server.retries==1);
    ack[3]=5;
    assert(server.handle(port,45,ack,4,send) && result[3]==6 && length==504);
    ack[3]=6;
    assert(server.handle(port,45,ack,4,send) && server.finished==5);
    const char bad[]="\0\1/readonly/firmware/image/modem_pr/../file\0octet";
    assert(request(bad,sizeof bad) && result[1]==5);
    const char del[]="\0\2/readwrite/mcfg.tmp\0octet\0unlink\0" "1";
    assert(request(del,sizeof del) && result[1]==6 && !server.files[0].exists && !server.files[0].used && !ram[0]);
    assert(request(rd,sizeof rd) && result[1]==5);
}
