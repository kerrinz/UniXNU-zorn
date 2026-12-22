// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../drivers/ZornAudio/ZornMpssQmap.h"
#include <cassert>
using ZornMpss::Qmap;
int main() {
    uint8_t ip4[21] = {0x45,0,0,21}, ip6[40] = {0x60}, wire[80] = {};
    assert(!Qmap::encode(wire,28,1,ip4,21));
    assert(Qmap::encode(wire,sizeof wire,1,ip4,21) == 29);
    assert(wire[0] == 64 && wire[4] == 4 && wire[3] == 21);
    wire[0] |= 3;
    wire[3] += 3;
    assert(Qmap::encode(wire+32,48,1,ip6,40) == 48);
    unsigned count = 0;
    auto receive = [&](const uint8_t *p,unsigned n) {
        ++count;
        assert((n == 21 && p[0] == 0x45) || (n == 40 && p[0] == 0x60));
    };
    assert(Qmap::ingress(wire,sizeof wire,1,receive) && count == 2);
    assert(Qmap::ingress(wire,sizeof wire,2,receive) && count == 2);
    assert(!Qmap::ingress(wire,79,1,receive));
    wire[33] = 4;
    unsigned muxes = 0;
    const auto multi = [&](uint32_t mux,const uint8_t *ip,unsigned len,uint32_t version) {
        assert((mux==1 && len==21 && version==4) || (mux==4 && len==40 && version==6));
        assert(ip[0]>>4 == version);
        muxes = (muxes<<4) | mux;
    };
    assert(Qmap::ingressAny(wire,sizeof wire,multi) && muxes==0x14);
    wire[33] = 5;
    assert(Qmap::ingressAny(wire,sizeof wire,multi) && muxes==0x141);
    wire[4] |= 1;
    assert(!Qmap::ingressAny(wire,sizeof wire,multi));
    assert(!Qmap::ingress(wire,sizeof wire,1,receive));
    wire[4] = 4;
    wire[0] = 0x7f;
    assert(!Qmap::ingress(wire,sizeof wire,1,receive));
    ip4[3] = 20;
    assert(!Qmap::encode(wire,sizeof wire,1,ip4,21));
}
