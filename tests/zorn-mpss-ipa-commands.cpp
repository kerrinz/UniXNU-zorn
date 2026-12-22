// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../drivers/ZornAudio/ZornMpssIpaCommands.h"
#include <cassert>
using Cmd = ZornMpss::IpaCommands;
int main() {
    uint8_t data[Cmd::bytes],tre[16*Cmd::count];
    assert(!Cmd::build(data,sizeof data,tre,sizeof tre-1));
    assert(Cmd::build(data,sizeof data,tre,sizeof tre));
    for (unsigned i=0; i<Cmd::count; ++i) {
        auto *t = tre+16*i;
        assert(cic_rd64(t) == Cmd::base+Cmd::payloadOffset+32*i);
        assert(cic_rd32(t+12) == ((i==3 || i==11) ? 0x30600u : 0x30001u));
    }
    auto *v4 = data+Cmd::payloadOffset+32*4;
    assert(cic_rd64(v4) == Cmd::base+16);
    assert(cic_rd64(v4+8) == (0x1528ULL<<40 | 0x98ULL<<28 | 0x1488ULL<<12 | 0x98));
    assert(cic_rd64(data+8) == 0x9004);
    for (unsigned i=Cmd::zeroOffset; i<sizeof data; ++i) assert(!data[i]);
}
