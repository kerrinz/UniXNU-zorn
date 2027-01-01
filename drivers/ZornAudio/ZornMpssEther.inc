// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included in ZornPdp. Only the transport worker handles Ethernet frames.
using ZornMpss::CellLease;
static CellLease lease;
static unsigned offers,acks,arps,webTx,webRx,dnsTx,dnsRx;
static uint8_t frame[1514],reply[342],incoming[1514];

static IOService *controller;
static bool publish() {
    // configd only watches BSD interfaces after the kernel network stack has
    // published its registry service. Wi-Fi normally starts it first, but
    // cellular must also work with Wi-Fi absent or still probing.
    auto *stack=IORegistryEntry::fromPath("/IOResources/IONetworkStack", gIOServicePlane);
    if (stack) stack->release();
#if UNIXNU_IOS26
    else MiniIONetworkStackStart();
#else
    else fuxi_network_stack_probe();
#endif
    auto *platform=IOService::getPlatform();
    auto *parent=OSTypeAlloc(IOService);
    if (!parent || !platform || !parent->init() || !parent->attach(platform)) {
        OSSafeReleaseNULL(parent);
        return false;
    }
    parent->setName("ZornIPAController");
    parent->setProperty("IOMACAddress",const_cast<uint8_t *>(CellLease::host),6);
    parent->setProperty("IOBuiltin",true);
    if (!parent->start(platform)) {
        parent->detach(platform);
        parent->release();
        return false;
    }
    parent->registerService();
    auto *iface=OSTypeAlloc(ZornCellEthernet);
    if (iface && iface->init() && iface->attach(parent)) {
        iface->setName("ZornCellEthernet");
        iface->setProperty("IOInterfaceName","en1");
        iface->setProperty("BSD Name","en1");
        iface->setProperty("IOInterfaceNamePrefix","en");
        iface->setProperty("IOInterfaceUnit",1ULL,32);
        iface->setProperty("IOInterfaceType",(unsigned long long)IFT_ETHER,32);
        iface->setProperty("IOBuiltin",true);
        iface->setProperty("HiddenConfiguration",true);
        if (iface->start(parent)) {
            iface->registerService();
            iface->release();
            controller=parent;
            return true;
        }
        iface->detach(parent);
    }
    OSSafeReleaseNULL(iface);
    parent->terminate();
    parent->release();
    return false;
}
static void unpublish() {
    if (controller) { controller->terminate(); OSSafeReleaseNULL(controller); }
}
static void linkEvent(bool up) {
    if (!device) return;
    net_event_data ev={};
    ev.if_family=ifnet_family(device);
    ev.if_unit=ifnet_unit(device);
    strlcpy(ev.if_name,ifnet_name(device),sizeof ev.if_name);
    _Alignas(kern_event_msg) uint8_t raw[KEV_MSG_HEADER_SIZE+sizeof ev]={};
    auto *msg=reinterpret_cast<kern_event_msg *>(raw);
    msg->total_size=sizeof raw;
    msg->vendor_code=KEV_VENDOR_APPLE;
    msg->kev_class=KEV_NETWORK_CLASS;
    msg->kev_subclass=KEV_DL_SUBCLASS;
    msg->event_code=up ? KEV_DL_LINK_ON : KEV_DL_LINK_OFF;
    memcpy(raw+KEV_MSG_HEADER_SIZE,&ev,sizeof ev);
    // Deliver through the interface so configd receives the same link event
    // as a native Ethernet provider. Posting the global kevent alone leaves
    // configd querying media without starting DHCP.
    const errno_t rc=ifnet_event(device,msg);
    mpssLog("K80 MPSS en1 link event up=%u rc=%d\n",unsigned(up),rc);
}
static void interfaceEvent() {
    if (!device) return;
    net_event_data ev={};
    ev.if_family=ifnet_family(device);
    ev.if_unit=ifnet_unit(device);
    strlcpy(ev.if_name,ifnet_name(device),sizeof ev.if_name);
    _Alignas(kern_event_msg) uint8_t raw[KEV_MSG_HEADER_SIZE+sizeof ev]={};
    auto *msg=reinterpret_cast<kern_event_msg *>(raw);
    msg->total_size=sizeof raw;
    msg->vendor_code=KEV_VENDOR_APPLE;
    msg->kev_class=KEV_NETWORK_CLASS;
    msg->kev_subclass=KEV_DL_SUBCLASS;
    msg->event_code=KEV_DL_IF_ATTACHED;
    memcpy(raw+KEV_MSG_HEADER_SIZE,&ev,sizeof ev);
    const errno_t rc=ifnet_event(device,msg);
    mpssLog("K80 MPSS en1 attached event rc=%d\n",rc);
}
static void stats() {
    mpssLog("K80 MPSS en1 offer=%u ack=%u arp=%u dns=%u/%u webBytes=%u/%u\n",
            offers,acks,arps,dnsTx,dnsRx,webTx,webRx);
}
static void observe(const uint8_t *p,unsigned n,bool tx) {
    if (n<24 || (CellLease::u16(p+6)&0x1fff)) return;
    const unsigned h=(p[0]&15)*4;
    if (h<20 || h+4>n || (p[9]!=6 && p[9]!=17)) return;
    const auto port=CellLease::u16(p+h+(tx?2:0));
    if (port==53) {
        auto &count=tx?dnsTx:dnsRx;
        if (++count==1) stats();
    }
    if (port==80 || port==443) {
        auto &bytes=tx?webTx:webRx;
        auto before=bytes;
        bytes+=n;
        if (!before || bytes/1048576!=before/1048576) stats();
    }
}
static void inject(const uint8_t *data,unsigned n) {
    mbuf_t m=nullptr;
    unsigned int chunks=1;
    if (n<14 || mbuf_allocpacket(MBUF_DONTWAIT,n+2,&chunks,&m) || !m) return;
    mbuf_setdata(m,static_cast<uint8_t *>(mbuf_data(m))+2,0);
    if (mbuf_copyback(m,0,n,data,MBUF_DONTWAIT) || mbuf_len(m)<14) {mbuf_freem(m);return;}
    auto *hdr=static_cast<uint8_t *>(mbuf_data(m));
    mbuf_pkthdr_setrcvif(m,device);
    mbuf_pkthdr_setheader(m,hdr);
    mbuf_adj(m,14);
    bpf_tap_in(device,DLT_EN10MB,m,hdr,14);
    ifnet_stat_increment_param inc={};
    inc.packets_in=1;
    inc.bytes_in=n;
    ifnet_input(device,m,&inc);
}
static errno_t etherOutput(ifnet_t ifp,mbuf_t m) {
    __atomic_fetch_add(&outputCalls,1u,__ATOMIC_RELAXED);
    const size_t len=mbuf_pkthdr_len(m);
    if (!__atomic_load_n(&active,__ATOMIC_ACQUIRE) || len<14 || len>1514) {
        mbuf_freem(m);
        __atomic_fetch_add(&txDropped,1u,__ATOMIC_RELAXED);
        return ENETDOWN;
    }
    bpf_tap_out(ifp,DLT_EN10MB,m,nullptr,0);
    if (!txLock) {
        mbuf_freem(m);
        __atomic_fetch_add(&txDropped,1u,__ATOMIC_RELAXED);
        return ENETDOWN;
    }
    IOLockLock(txLock);
    // stop() can drain the FIFO while we wait for the lock.
    if (__atomic_load_n(&active,__ATOMIC_ACQUIRE) && txCount<128) {
        mbuf_setnextpkt(m,nullptr);
        if (txTail) mbuf_setnextpkt(txTail,m);
        else txHead=m;
        txTail=m;
        ++txCount;
        IOLockUnlock(txLock);
        __atomic_fetch_add(&queuedFrames,1u,__ATOMIC_RELAXED);
        return 0;
    }
    IOLockUnlock(txLock);
    mbuf_freem(m);
    __atomic_fetch_add(&txDropped,1u,__ATOMIC_RELAXED);
    return ENOBUFS;
}
static bool hasIpv4() {
    if (!device) return false;
    ifaddr_t *list=nullptr;
    const bool ok=!ifnet_get_address_list_family(device,&list,AF_INET) && list && list[0]!=nullptr;
    if (list) ifnet_free_address_list(list);
    return ok;
}
static errno_t etherControl(ifnet_t ifp,unsigned long op,void *arg) {
    if (op==SIOCGIFMEDIA
#ifdef SIOCGIFMEDIA32
        || op==SIOCGIFMEDIA32
#endif
#ifdef SIOCGIFMEDIA64
        || op==SIOCGIFMEDIA64
#endif
    ) {
        __atomic_fetch_add(&mediaQueries,1u,__ATOMIC_RELAXED);
        auto *m=static_cast<ifmediareq *>(arg);
        m->ifm_active=m->ifm_current=IFM_ETHER|IFM_AUTO;
        m->ifm_mask=0;
        m->ifm_status=IFM_AVALID|(__atomic_load_n(&active,__ATOMIC_ACQUIRE)?IFM_ACTIVE:0);
        user_addr_t list=USER_ADDR_NULL;
#ifdef SIOCGIFMEDIA64
        if (op==SIOCGIFMEDIA64) list=static_cast<ifmediareq64 *>(arg)->ifmu_ulist;
#endif
#ifdef SIOCGIFMEDIA32
        if (op==SIOCGIFMEDIA32) list=CAST_USER_ADDR_T(static_cast<ifmediareq32 *>(arg)->ifmu_ulist);
#endif
        if (op==SIOCGIFMEDIA) list=static_cast<ifmediareq64 *>(arg)->ifmu_ulist;
        int err=0;
        if (list!=USER_ADDR_NULL && m->ifm_count>0) err=copyout(&m->ifm_current,list,sizeof(int));
        m->ifm_count=1;
        return err;
    }
    if (op==SIOCADDMULTI || op==SIOCDELMULTI || op==SIOCSIFMEDIA) return 0;
    if (op==SIOCSIFMTU) return unsigned(static_cast<ifreq *>(arg)->ifr_mtu)==lease.mtu?0:EINVAL;
    return control(ifp,op,arg);
}
static int startEther(uint32_t address,uint32_t gateway,uint32_t mask,uint32_t dns,unsigned mtu) {
    if (!lease.setup(address,gateway,mask,dns,mtu)) {
        mpssLog("K80 MPSS en1 invalid lease mtu=%u\n",mtu);
        return EINVAL;
    }
    mpssLog("K80 MPSS en1 lease prefix=%u gwMatch=%u dnsOnLink=%u\n",
            unsigned(__builtin_popcount(lease.mask)),
            unsigned(lease.router==gateway),
            unsigned((lease.dns&lease.mask)==(lease.ip&lease.mask)));
    if (!txLock) {
        txLock=IOLockAlloc();
        if (!txLock) return ENOMEM;
    }
    ifnet_init_eparams e={};
    e.ver=IFNET_INIT_CURRENT_VERSION;
    e.len=sizeof e;
    // Keep the legacy registration path used by the native en0 provider.
    // Without it configd can see en1 in ifconfig while never issuing DHCP.
    e.flags=IFNET_INIT_LEGACY|IFNET_INIT_NX_NOAUTO;
    e.name="en"; e.unit=1;
    e.uniqueid="zorn-ipa-en1"; e.uniqueid_len=12;
    e.family=IFNET_FAMILY_ETHERNET;
    e.subfamily=IFNET_SUBFAMILY_ANY;
    e.type=IFT_ETHER;
    // The legacy allocator requires an output callback and clears start/
    // pre_enqueue. Outbound frames enter our lock-protected FIFO via etherOutput.
    e.output=etherOutput;
    e.demux=ether_demux;
    e.add_proto=ether_add_proto;
    e.del_proto=ether_del_proto;
    e.check_multi=ether_check_multi;
    e.framer_extended=ether_frameout_extended;
    e.ioctl=etherControl;
    static const uint8_t broadcast[]={255,255,255,255,255,255};
    e.broadcast_addr=broadcast;
    e.broadcast_len=6;
    ifnet_t ifp=nullptr;
    int rc=ifnet_allocate_extended(&e,&ifp);
    if (rc) {
        mpssLog("K80 MPSS en1 ifnet alloc=%d\n",rc);
        return rc;
    }
    ifnet_set_capabilities_enabled(ifp,0,-1);
    ifnet_set_offload(ifp,0);
    ifnet_set_mtu(ifp,mtu);
    ifnet_set_flags(ifp,IFF_BROADCAST|IFF_SIMPLEX|IFF_MULTICAST,0xffff);
    // Configd sees Ethernet for DHCP, but background transfers use the SIM.
    rc=ifnet_set_eflags(ifp,IFEF_EXPENSIVE,IFEF_EXPENSIVE);
    if (rc) {
        ifnet_release(ifp);
        return rc;
    }
    ifnet_set_baudrate(ifp,100000000);
    ifnet_set_hdrlen(ifp,14);
    ifnet_set_addrlen(ifp,6);
    rc=ifnet_attach(ifp,nullptr);
    if (rc) {
        mpssLog("K80 MPSS en1 ifnet attach=%d\n",rc);
        ifnet_release(ifp);
        return rc;
    }
    rc=ifnet_set_lladdr(ifp,CellLease::host,6);
    if (!rc) rc=bpf_attach(ifp,DLT_EN10MB,14,nullptr,nullptr);
    if (rc) {
        mpssLog("K80 MPSS en1 lladdr/bpf=%d\n",rc);
        ifnet_detach(ifp);
        ifnet_release(ifp);
        return rc;
    }
    device=ifp;
    __atomic_store_n(&active,true,__ATOMIC_RELEASE);
    ifnet_set_flags(ifp,IFF_UP|IFF_RUNNING,IFF_UP|IFF_RUNNING);
    // Publish a preconfigured IONetworkInterface (IOBuiltin + HiddenConfiguration)
    // so iOS configd synthesizes a live DHCP service in SCDynamicStore without
    // modifying preferences.plist.
    const bool pub=publish();
    mpssLog("K80 MPSS en1 published=%u expensive=%u\n",unsigned(pub),
            unsigned(!!(ifnet_eflags(ifp)&IFEF_EXPENSIVE)));
    if (!pub) { stop(); return ENXIO; }
    interfaceEvent();
    linkEvent(true);
    return 0;
}
template<class Send>
static bool sendFrame(mbuf_t m,Send send) {
    const unsigned n=mbuf_pkthdr_len(m);
    const bool copied=n>=14 && n<=sizeof frame && !mbuf_copydata(m,0,n,frame);
    mbuf_freem(m);
    if (!copied) return false;
    const unsigned local=lease.answer(frame,n,reply);
    if (local) {
        if (local==42) ++arps;
        else if (reply[284]==2) ++offers;
        else if (reply[284]==5) ++acks;
        if (local!=42 || arps==1) stats();
        inject(reply,local);
        return false;
    }
    const auto *ip=frame+14;
    if (n<34 || CellLease::u16(frame+12)!=0x800 || ip[0]>>4!=4 ||
        CellLease::u32(ip+12)!=lease.ip || ip[16]>=224 ||
        CellLease::u32(ip+16)==lease.router ||
        CellLease::u32(ip+16)==(lease.ip|~lease.mask)) return false;
    const unsigned length=CellLease::u16(ip+2);
    if (length>n-14 || length>lease.mtu || !send(ip,length)) return false;
    observe(ip,length,true);
    ifnet_stat_increment_out(device,1,n,0);
    return true;
}
