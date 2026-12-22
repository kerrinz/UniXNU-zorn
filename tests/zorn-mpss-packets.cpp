// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../drivers/ZornAudio/ZornMpssPackets.h"
#include <cassert>
#include <cstring>
using namespace ZornMpss;
struct Io {
    unsigned head;
    bool healthy() {return true;}
    void sync(const void *,unsigned) {}
    void write(unsigned,unsigned) {}
    unsigned read(unsigned) {return head;}
};
template<unsigned i>
void exercise() {
    GsiPlan plan = {};
    assert(planGsi(true,{16,16,20,0,0x5000},gsiRingBase,gsiRingBase+gsiRingBytes,
                   [](unsigned at){return at==gsiStatus?1u:24u;},plan));
    static uint8_t dma[PacketRing<1>::offset+PacketRing<1>::bytes];
    uint8_t ip[20]={0x45,0,0,20};
    constexpr bool tx=PacketRing<i>::tx;
    {
        PacketRing<i> ring={};
        Io io={};
        unsigned seen=0;
        auto r=plan.rings[i];
        auto c=gsiChannels[i];
        if constexpr(tx) {
            for(unsigned j=0;j<ring.slots;++j) assert(ring.post(io,plan,dma,ip,20));
        } else assert(ring.replenish(io,plan,dma));
        assert(ring.outstanding()==ring.slots);
        for(unsigned j=0;j<ring.slots;++j) {
            auto *tre=dma+(r.tre-gsiRingBase)+j*16;
            assert(cic_rd64(tre)==gsiRingBase+ring.buffer(j));
            assert((tre[8]+256u*tre[9])==(tx?28:ring.stride));
        }
        for(unsigned j=0;j<1100;++j) {
            assert(!ring.post(io,plan,dma,ip,20));
            auto pos=j%c.entries*16;
            auto *ev=dma+(r.event-gsiRingBase)+pos;
            cic_le64(ev,r.tre+pos);
            ev[8]=28; ev[11]=2; ev[15]=c.channel;
            if(!tx) assert(Qmap::encode(dma+ring.buffer(j),8192,1,ip,20)==28);
            io.head=r.event+(j+1)%c.entries*16;
            assert(ring.poll(io,plan,dma,[&](const uint8_t *p,unsigned n){
                assert(Qmap::ingress(p,n,1,[&](const uint8_t *b,unsigned len){
                    assert(len==20 && !memcmp(b,ip,20)); ++seen;
                }));
            }));
            assert(ring.post(io,plan,dma,ip,20));
        }
        assert(seen==(tx?0:1100));
        io.head=r.event+33;
        assert(!ring.poll(io,plan,dma,[](const uint8_t*,unsigned){}));
        assert(ring.failed);
    }
}
int main() {
    exercise<1>();
    exercise<2>();
    exercise<3>();
}
