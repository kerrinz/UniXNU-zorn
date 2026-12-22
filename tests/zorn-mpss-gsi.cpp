// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../drivers/ZornAudio/ZornMpssGsi.h"
#include <cassert>
using namespace ZornMpss;
struct Model {
    uint32_t regs[0x26000/4];
    unsigned commands, timeout;
    bool healthy() { return true; }
    void delay() {}
    uint32_t read(unsigned at) { assert(at < sizeof regs && !(at&3)); return regs[at/4]; }
    void write(unsigned at,uint32_t v) {
        auto &r = regs[at/4];
        if (at == 0x25008 || at == 0x25010) {
            if (++commands == timeout) return;
            bool ev = at == 0x25010;
            auto &c = regs[GsiSetup::context(ev,v&255)/4];
            const auto op = v>>24;
            c = (op == 10 ? 0u : op == 9 ? 1u : op+1u)<<20;
            regs[(ev ? 0x2509c : 0x25090)/4] |= 1u<<(v&255);
        } else if (at == 0x25098 || at == 0x250a4) regs[(at-8)/4] &= ~v;
        else if (at < 0x20000 && !(at&127)) r = (r & (15u<<20)) | v;
        else r = v;
    }
};
int main() {
    GsiPlan plan = {};
    assert(planGsi(true,{16,16,20,0,0x5000},gsiRingBase,gsiRingBase+gsiRingBytes,
                   [](unsigned at){return at == gsiStatus ? 1u : 24u;},plan));
    Model m = {};
    GsiSetup g = {};
    m.regs[GsiSetup::context(false,1)/4] = 2u<<20;
    assert(!g.setup(m,plan) && !m.commands);
    m = {};
    assert(g.setup(m,plan) && g.pairs == 4 && m.commands == 8);
    assert(m.read(0x24800) == gsiRingBase+8192-16);
    assert(g.transition(m,0,1) && g.transition(m,0,2) && g.transition(m,0,9));
    assert(g.releaseUnused(m) && m.commands == 19 && !g.pairs);
    g = {};
    m.timeout = 22;
    assert(!g.setup(m,plan) && g.phase == GsiSetup::Uncertain && g.pairs == 1);
    assert(!g.releaseUnused(m) && !g.setup(m,plan) && m.commands == 22);
}
