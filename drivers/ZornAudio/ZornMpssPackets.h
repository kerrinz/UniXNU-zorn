// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ZornMpssIpaCommands.h"
#include "ZornMpssQmap.h"

namespace ZornMpss {
// One worker, one TRE per transfer. Keep the packet slot until the exact
// corresponding completion arrives, even across a ring wrap.
template<unsigned i>
struct PacketRing {
    static_assert(i>=1 && i<=3,"AP packet channel");
    static constexpr bool tx = gsiChannels[i].tx;
    static constexpr unsigned slots = i==1 ? 4 : 8, stride = tx ? 4096 : 8192, bytes = slots*stride;
    static constexpr unsigned offset = gsiRingBytes+IpaCommands::bytes+
        (i==3 ? 0 : i==2 ? 65536 : 98304);
    unsigned posted, completed;
    bool failed;
    unsigned outstanding() const { return posted-completed; }
    static unsigned buffer(unsigned seq) {
        return offset+(seq%slots)*stride;
    }
    template<class IO>
    bool post(IO &io,const GsiPlan &plan,uint8_t *dma,
              const uint8_t *ip=nullptr,unsigned length=0,uint8_t mux=1) {
        if (failed || !dma || !io.healthy() || outstanding()>=slots) return false;
        const auto &r=plan.rings[i];
        const unsigned off=buffer(posted);
        unsigned n=stride;
        if (tx) {
            n=Qmap::encode(dma+off,stride,mux,ip,length);
            if (!n) return false;
        }
        auto *tre=dma+(r.tre-gsiRingBase)+(posted%gsiChannels[i].entries)*16;
        cic_tre(tre,gsiRingBase+off,n,CIC_CMD_NONE,true,tx);
        io.sync(dma+off,n);
        io.sync(tre,16);
        ++posted;
        io.write(0x24000+8*gsiChannels[i].channel,r.tre+(posted%gsiChannels[i].entries)*16);
        return true;
    }
    template<class IO>
    bool replenish(IO &io,const GsiPlan &plan,uint8_t *dma) {
        static_assert(!tx,"only receive rings can be replenished");
        while (outstanding()<slots)
            if (!post(io,plan,dma)) return false;
        return true;
    }
    template<class IO,class Receive>
    bool poll(IO &io,const GsiPlan &plan,uint8_t *dma,Receive receive) {
        if (failed || !dma || !io.healthy()) return false;
        const auto &r=plan.rings[i];
        const auto &c=gsiChannels[i];
        const unsigned head=io.read(0x1c010+i*128)-r.event;
        if (head>=r.bytes || (head&15)) { failed=true; return false; }
        const unsigned count=(head/16+c.entries-completed%c.entries)%c.entries;
        if (count>outstanding()) { failed=true; return false; }
        for (unsigned j=0;j<count;++j) {
            const unsigned pos=completed%c.entries*16;
            const auto *ev=dma+(r.event-gsiRingBase)+pos;
            io.sync(ev,16);
            const unsigned n=ev[8]|(unsigned(ev[9])<<8);
            if (cic_rd64(ev)!=r.tre+pos || cic_event_chid(ev)!=c.channel ||
                cic_event_code(ev)!=2 || (!tx && n>stride)) {
                failed=true;
                return false;
            }
            if (!tx && n) {
                auto *p=dma+buffer(completed);
                io.sync(p,n);
                receive(p,n);
            }
            ++completed;
            io.write(0x24800+8*i,r.event+pos);
        }
        return true;
    }
};
}
