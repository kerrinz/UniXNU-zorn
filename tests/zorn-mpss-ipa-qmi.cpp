// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../drivers/ZornAudio/ZornMpssIpaQmi.h"
#include <cassert>
using namespace ZornMpss;
int main() {
    IpaCaps caps = {16,16,20,0,0x5000};
    uint8_t wire[192] = {};
    auto n = ipaInitDriver(wire,sizeof wire,0x7123,caps);
    ci_msg m = {};
    assert(n == 158 && ci_parse(wire,n,&m) && m.id == 0x21 && m.txn == 0x7123);
    uint16_t size = 0;
    auto v = ci_find(&m,0x17,&size);
    assert(v && size == 4 && ci_le32(v) == 24);
    v = ci_find(&m,0x16,&size);
    assert(v && size == 8 && ci_le32(v)+ci_le32(v+4) == 0x45e0);
    v = ci_find(&m,0x18,&size);
    assert(v && size == 1 && !*v);
    assert(!ci_find(&m,0x1a,&size));
    assert(!ipaInitDriver(wire,n-1,1,caps));
    caps.offset = 8;
    assert(!ipaInitDriver(wire,sizeof wire,1,caps));
}
