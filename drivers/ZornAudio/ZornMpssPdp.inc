// SPDX-License-Identifier: BSD-2-Clause
// Raw-IP KPI adapted from UniXNU QcomBaseband/baseband/coachz_bb_pdp.cpp.
// Only the transport worker dequeues packets and operates the IPA rings.
#include <sys/socket.h>
#include <sys/sockio.h>
#include <sys/kpi_socket.h>
#include <sys/kpi_mbuf.h>
#include <net/if.h>
#include <net/if_types.h>
#include <net/kpi_interface.h>
#include <net/kpi_protocol.h>
#include <netinet/in.h>
#include <net/route.h>
#include "ZornMpssWeb.h"
#include "ZornMpssEther.h"
#include <IOKit/IOService.h>
#include <IOKit/IOPlatformExpert.h>
#include <libkern/c++/OSNumber.h>
#if UNIXNU_IOS26
extern void MiniIONetworkStackStart();
#else
extern "C" void fuxi_network_stack_probe(void);
#endif
// Base metaclass supplied by the same MiniIONetworkStack / RedwoodWLAN
// build used by ZornWifiNet26. No Wi-Fi controller or Apple80211 role.
class IONetworkInterface : public IOService {
    OSDeclareDefaultStructors(IONetworkInterface);
};
class ZornCellEthernet : public IONetworkInterface {
    OSDeclareDefaultStructors(ZornCellEthernet);
};
OSDefineMetaClassAndStructors(ZornCellEthernet, IONetworkInterface);
#include <sys/kern_event.h>
#include <net/ethernet.h>
#include <net/if_media.h>
#include <net/if_ether.h>
extern "C" {
#include <net/bpf.h>
}
namespace { void mpssLog(const char *,...) __attribute__((format(printf,1,2))); }

namespace ZornPdp {
static ifnet_t device;
#include "ZornMpssWeb.inc"
static bool active,systemData;
static unsigned queuedFrames,mediaQueries,outputCalls,txCount,txDropped;
static IOLock *txLock;
static mbuf_t txHead,txTail;
static uint8_t packet[1500];
static errno_t demux(ifnet_t,mbuf_t m,char *,protocol_family_t *family) {
    uint8_t first;
    if (mbuf_copydata(m,0,1,&first) || (first>>4)!=4) return EPROTONOSUPPORT;
    *family = PF_INET;
    return 0;
}
static errno_t input(ifnet_t,protocol_family_t f,mbuf_t m,char *) {
    if (proto_input(f,m)) mbuf_freem(m);
    return 0;
}
static errno_t control(ifnet_t ifp,unsigned long op,void *arg) {
    if (op==SIOCSIFFLAGS || op==SIOCSIFADDR || op==SIOCAIFADDR || op==SIOCSIFDSTADDR) return 0;
    if (op!=SIOCGIFDEVMTU) return EOPNOTSUPP;
    auto &mtu=static_cast<ifreq *>(arg)->ifr_devmtu;
    mtu.ifdm_current=ifnet_mtu(ifp);
    mtu.ifdm_min=576;
    mtu.ifdm_max=sizeof packet;
    return 0;
}
static errno_t enqueuePacket(ifnet_t ifp,mbuf_t m) {
    if (!__atomic_load_n(&active,__ATOMIC_ACQUIRE) || mbuf_pkthdr_len(m)>ifnet_mtu(ifp)) {
        mbuf_freem(m);
        return ENETDOWN;
    }
    return ifnet_enqueue(ifp,m);
}
static void stop();
#include "ZornMpssEther.inc"
static void stop() {
    if (!device) return;
    if (!systemData) fetch.stop();
    __atomic_store_n(&active,false,__ATOMIC_RELEASE);
    ifnet_set_flags(device,0,IFF_RUNNING|IFF_UP);
    if (systemData) {
        linkEvent(false);
        stats();
        unpublish();
        if (txLock) {
            IOLockLock(txLock);
            mbuf_t m=txHead;
            txHead=txTail=nullptr;
            txCount=0;
            IOLockUnlock(txLock);
            while (m) {
                mbuf_t next=mbuf_nextpkt(m);
                mbuf_setnextpkt(m,nullptr);
                mbuf_freem(m);
                m=next;
            }
        }
    }
    ifnet_detach(device);
    ifnet_release(device);
    device=nullptr;
}
static int start(uint32_t addr,uint32_t gateway,uint32_t mtu) {
    if (!addr || !gateway || device || (mtu && mtu<576)) return EINVAL;
    ifnet_init_eparams init={};
    init.ver=IFNET_INIT_CURRENT_VERSION;
    init.len=sizeof init;
    init.name="pdp_ip";
    init.uniqueid="pdp_ip0";
    init.uniqueid_len=7;
    init.family=IFNET_FAMILY_CELLULAR;
    init.type=IFT_CELLULAR;
    init.sndq_maxlen=64;
    init.pre_enqueue=enqueuePacket;
    init.start=[](ifnet_t) {};
    init.demux=demux;
    init.ioctl=control;
    init.add_proto=[](ifnet_t,protocol_family_t f,const ifnet_demux_desc *,uint32_t)->errno_t {
        return f==PF_INET?0:EPROTONOSUPPORT;
    };
    init.del_proto=[](ifnet_t,protocol_family_t)->errno_t {return 0;};
    ifnet_t ifp=nullptr;
    int rc=ifnet_allocate_extended(&init,&ifp);
    if (rc) return rc;
    ifnet_set_mtu(ifp,mtu && mtu<sizeof packet?mtu:sizeof packet);
    ifnet_set_flags(ifp,IFF_POINTOPOINT|IFF_MULTICAST,0xffff);
    ifnet_set_eflags(ifp,IFEF_NOAUTOIPV6LL,IFEF_NOAUTOIPV6LL);
    rc=ifnet_attach(ifp,nullptr);
    if (rc) {ifnet_release(ifp);return rc;}
    device=ifp;
    ifnet_attach_proto_param proto={};
    proto.input=input;
    proto.pre_output=[](ifnet_t,protocol_family_t,mbuf_t *,const sockaddr *,void *,char *,char *)->errno_t {return 0;};
    rc=ifnet_attach_protocol(device,PF_INET,&proto);
    if (rc && rc!=EEXIST) {stop();return rc;}
    socket_t sock=nullptr;
    rc=sock_socket(PF_INET,SOCK_DGRAM,0,nullptr,nullptr,&sock);
    if (!rc) {
        ifaliasreq req={};
        memcpy(req.ifra_name,"pdp_ip0",8);
        auto set=[](void *out,uint32_t value) {
            sockaddr_in a={};
            a.sin_len=sizeof a;
            a.sin_family=AF_INET;
            a.sin_addr.s_addr=htonl(value);
            memcpy(out,&a,sizeof a);
        };
        set(&req.ifra_addr,addr);
        set(&req.ifra_broadaddr,gateway);
        set(&req.ifra_mask,UINT32_MAX);
        rc=sock_ioctl(sock,SIOCAIFADDR,&req);
        sock_close(sock);
    }
    if (!rc) rc=ifnet_set_flags(ifp,IFF_UP|IFF_RUNNING,IFF_UP|IFF_RUNNING);
    if (rc) {stop();return rc;}
    __atomic_store_n(&active,true,__ATOMIC_RELEASE);
    return 0;
}
static void receive(const uint8_t *ip,unsigned n) {
    if (!device || !n || n>ifnet_mtu(device) || ip[0]>>4!=4) return;
    if (systemData) {
        if (n>1500 || n<20 || CellLease::u32(ip+16)!=lease.ip) return;
        CellLease::envelope(incoming,0x800);
        memcpy(incoming+14,ip,n);
        observe(ip,n,false);
        inject(incoming,n+14);
        return;
    }
    mbuf_t m=nullptr;
    if (mbuf_allocpacket(MBUF_DONTWAIT,n,nullptr,&m)) return;
    if (mbuf_copyback(m,0,n,ip,MBUF_DONTWAIT)) {mbuf_freem(m);return;}
    mbuf_pkthdr_setrcvif(m,device);
    mbuf_pkthdr_setheader(m,mbuf_data(m));
    ifnet_stat_increment_param inc={};
    inc.packets_in=1;
    inc.bytes_in=n;
    ifnet_input(device,m,&inc);
}
template<class Send>
static bool transmit(Send send) {
    mbuf_t m=nullptr;
    if (!device) return false;
    if (systemData) {
        if (!txLock) return false;
        IOLockLock(txLock);
        m=txHead;
        if (m) {
            txHead=mbuf_nextpkt(m);
            if (!txHead) txTail=nullptr;
            mbuf_setnextpkt(m,nullptr);
            --txCount;
        }
        IOLockUnlock(txLock);
        if (!m) return false;
        return sendFrame(m,send);
    }
    if (ifnet_dequeue(device,&m) || !m) return false;
    const auto n=mbuf_pkthdr_len(m);
    const bool ok=n && n<=sizeof packet && !mbuf_copydata(m,0,n,packet) &&
                  packet[0]>>4==4 && send(packet,n);
    mbuf_freem(m);
    ifnet_stat_increment_out(device,ok,ok?n:0,!ok);
    return ok;
}
}
