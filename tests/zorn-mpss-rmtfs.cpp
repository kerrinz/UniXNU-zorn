// SPDX-License-Identifier: BSD-2-Clause-Patent
// Link with the Houji battery/QcomQrtr.c implementation.
#include "../drivers/ZornAudio/ZornMpssRmtfs.h"
#include <cassert>
#include <cstring>
using ZornMpss::Rmtfs;

int main() {
    Rmtfs fs = {};
    alignas(4) uint8_t source[1024] = {}, shared[1024] = {};
    source[512] = 0x5a;
    fs.files[0] = {source,sizeof source,0,0};
    fs.node = 2;
    fs.physical = 0x10000000;
    fs.context = shared;
    fs.publish = [](void *ctx, uint32_t off, const uint8_t *src, uint32_t n) {
        assert(off == 0 && n == 512);
        memcpy(ctx,src,n);
        return true;
    };
    uint8_t input[128] = {}, output[25] = {};
    unsigned at = 7;
    auto tlv = [&](uint8_t type, const void *v, unsigned bytes) {
        input[at++] = type;
        input[at++] = bytes;
        input[at++] = 0;
        memcpy(input+at,v,bytes);
        at += bytes;
    };
    auto send = [&](unsigned op, unsigned port = 88) {
        input[1]++;
        input[3] = op;
        input[5] = at-7;
        const unsigned n = fs.request(2,port,input,at,output,sizeof output);
        assert(n >= 14 && n == 7u+output[5] && output[0] == 2);
        assert(input[1] == output[1] && input[3] == output[3]);
        at = 7;
        return int(output[12]);
    };
    uint32_t id = 0, bytes = 1024;
    tlv(1,"/boot/modem_fs1",15);
    assert(!send(1) && Rmtfs::le32(output+17) == id);
    tlv(1,"/boot/modem_fs1",15);
    assert(!send(1,89) && Rmtfs::le32(output+17) == id);
    tlv(1,"/boot/unknown",13);
    assert(send(1) == 1 && fs.failure == Rmtfs::UnknownFile);
    tlv(1,&id,4);
    tlv(2,&bytes,4);
    assert(!send(4) && Rmtfs::le32(output+17) == fs.physical);
    // The allocation caller need not be either OPEN client. This
    // does not create a file handle.
    uint32_t token = UINT32_MAX;
    auto allocate = [&](uint32_t amount) {
        tlv(1,&token,4);
        tlv(2,&amount,4);
        return send(4,89);
    };
    assert(!allocate(fs.windowBytes) && Rmtfs::le32(output+17) == fs.physical);
    assert(allocate(0) && fs.failure == Rmtfs::Allocation);
    assert(allocate(fs.windowBytes+1) && fs.failure == Rmtfs::Allocation);
    tlv(1,&token,4);
    assert(send(2,89) && fs.failure == Rmtfs::BadId);
    auto io = [&](uint8_t direction, uint32_t first, uint32_t pa, bool invalidTail) {
        uint8_t sync = 0;
        uint8_t v[25] = {};
        v[0] = invalidTail ? 2 : 1;
        uint32_t vec[] = {first,pa,1,0,pa,UINT32_MAX};
        memcpy(v+1,vec,sizeof vec);
        tlv(1,&id,4);
        tlv(2,&direction,1);
        tlv(3,v,1+v[0]*12);
        tlv(4,&sync,1);
        return send(3,89);
    };
    id = 1;
    assert(io(0,1,fs.physical,false) && fs.failure == Rmtfs::Caller);
    id = 0;
    assert(io(0,1,fs.physical,true) == 1 && !shared[0]);
    assert(io(0,UINT32_MAX,fs.physical,false) == 1);
    assert(io(0,1,fs.physical-1,false) == 1);
    assert(io(0,1,fs.physical+fs.windowBytes-511,false) == 1);
    assert(io(1,1,fs.physical,false) == 1 && !shared[0] && source[512] == 0x5a);
    assert(fs.failure == Rmtfs::Write);
    tlv(1,&id,4);
    assert(!send(5) && output[17] == 1);
    assert(!io(0,1,fs.physical,false) && shared[0] == 0x5a);
    fs.shadowSource = reinterpret_cast<const volatile uint32_t *>(shared);
    shared[0]=0x37;
    assert(io(1,1,fs.physical,true) && source[512]==0x5a);
    assert(io(1,1,fs.physical+1,false) && source[512]==0x5a);
    assert(!io(1,1,fs.physical,false) && fs.shadowWrites==1);
    shared[0]=0;
    assert(!io(0,1,fs.physical,false) && shared[0]==0x37);
    tlv(1,&id,4);
    tlv(1,&id,4);
    assert(send(2) == 2);
    tlv(1,&id,4);
    assert(!send(2,90));
    assert(io(0,1,fs.physical,false) == 1);
    assert(!fs.request(3,88,input,at,output,sizeof output));
}
