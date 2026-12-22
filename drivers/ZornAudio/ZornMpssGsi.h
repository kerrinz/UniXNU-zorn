// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornMpssIpa.h"

namespace ZornMpss {
// AP EE 0 only, offsets relative to gsi-base. Linux drivers/net/ipa
// reg/gsi_reg-v5.0.c and gsi_channel_setup_one(). The worker is the
// sole producer. Do not start a channel or publish packet buffers here.
struct GsiSetup {
    enum Phase { Fresh, Configuring, Configured, Uncertain, Released };
    Phase phase;
    unsigned pairs, lastId, lastState;
    bool event;
    static constexpr unsigned context(bool ev,unsigned id) {
        return (ev ? 0x1c000 : 0x14000) + id*128;
    }
    template<class IO>
    static unsigned state(IO &io,bool ev,unsigned id) {
        return (io.read(context(ev,id)) >> 20) & 15;
    }
    // No control IRQs enabled during setup. Allocate and deallocate
    // have distinct final states, so poll those directly. Never replay
    // a command after an ambiguous completion or touch another EE.
    template<class IO>
    bool command(IO &io,bool ev,unsigned id,bool alloc) {
        event = ev;
        lastId = id;
        phase = Uncertain;
        lastState = state(io,ev,id);
        if (lastState != (alloc ? 0u : 1u) || !io.healthy()) return false;
        const unsigned bit = 1u << id;
        const unsigned pending = ev ? 0x2509c : 0x25090;
        if ((io.read(pending+4) | io.read(pending)) & bit) return false;
        io.write(ev ? 0x25010 : 0x25008,(alloc ? 0u : 10u<<24) | id);
        for (unsigned n = 0; n < 500; ++n) {
            io.delay();
            lastState = state(io,ev,id);
            if (!io.healthy() || lastState > 1) return false;
            if (lastState == (alloc ? 1u : 0u)) {
                io.write(pending+8,bit);
                phase = Configuring;
                return true;
            }
        }
        return false;
    }

    template<class IO>
    bool setup(IO &io,const GsiPlan &plan) {
        if (phase != Fresh || !io.healthy() || plan.events < 4 || plan.events > 32 ||
            plan.channels > 32 || plan.next != gsiRingBase+gsiRingBytes) return false;
        uint32_t next = gsiRingBase;
        for (unsigned i = 0; i < 4; ++i) {
            const auto &c = gsiChannels[i];
            const auto &r = plan.rings[i];
            if (c.channel >= plan.channels || r.bytes != c.entries*16 ||
                r.tre != next || (r.tre & (r.bytes-1)) || r.event != r.tre+r.bytes ||
                state(io,false,c.channel) || state(io,true,i)) return false;
            next = r.event+r.bytes;
        }
        if (next != plan.next) return false;
        for (unsigned i = 0; i < 4; ++i) {
            const auto &c = gsiChannels[i];
            const auto &r = plan.rings[i];
            if (!command(io,true,i,true)) return false;
            const auto e = context(true,i);
            io.write(e,0x10000082); // 16 byte GPI, wired interrupt
            io.write(e+4,r.bytes);
            io.write(e+8,r.event);
            io.write(e+12,0);
            io.write(e+32,0x10020);
            for (unsigned j = 9; j <= 13; ++j) io.write(e+j*4,0);
            io.write(0x24800+i*8,r.event+r.bytes-16);
            if (!command(io,false,c.channel,true)) return false;
            const auto ch = context(false,c.channel);
            io.write(ch,0x10000002 | (c.tx ? 128 : 0));
            io.write(ch+4,r.bytes | (i<<24));
            io.write(ch+8,r.tre);
            io.write(ch+12,0);
            io.write(ch+0x48,(1u<<24) | (i ? 1u<<10 : 15u));
            io.write(ch+0x4c,0);
            io.write(ch+0x50,0);
            io.write(ch+0x54,c.tlvs<<20);
            io.write(ch+0x58,(io.read(ch+0x58)&0xffff) | (32u<<16));
            if (!io.healthy() || state(io,true,i) != 1 || state(io,false,c.channel) != 1 ||
                io.read(ch+8) != r.tre || io.read(e+8) != r.event) {
                phase = Uncertain;
                return false;
            }
            ++pairs;
        }
        phase = Configured;
        return true;
    }
    // State transitions per gsi_reg.h. The caller drains all transactions
    // before STOP. A timeout never permits a second command on the channel.
    template<class IO>
    bool transition(IO &io,unsigned index,unsigned op) {
        if (phase != Configured || index >= pairs || (op != 1 && op != 2 && op != 9))
            return false;
        const unsigned from = op == 9 ? 3 : op;
        const unsigned to = op == 9 ? 1 : op+1;
        const unsigned id = gsiChannels[index].channel;
        lastId = id;
        event = false;
        phase = Uncertain;
        const uint32_t bit = 1u<<id;
        if (!io.healthy() || state(io,false,id) != from || state(io,true,index) != 1 ||
            ((io.read(0x25090)|io.read(0x25094)) & bit)) return false;
        io.write(0x25008,(op<<24)|id);
        for (unsigned n = 0; n < 500; ++n) {
            io.delay();
            lastState = state(io,false,id);
            if (!io.healthy() || lastState == 15) return false;
            if (lastState != to) continue;
            io.write(0x25098,bit);
            phase = Configured;
            return true;
        }
        return false;
    }

    template<class IO>
    bool releaseUnused(IO &io) {
        if (phase != Configured) return false;
        while (pairs) {
            const unsigned i = pairs-1;
            if (!command(io,false,gsiChannels[i].channel,false) ||
                !command(io,true,i,false)) return false;
            --pairs;
        }
        phase = Released;
        return true;
    }
};
}
