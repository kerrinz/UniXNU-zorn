// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included in ZornPdp. One nonblocking check per attached bearer, no Wi-Fi fallback.
static int scopedRoute(uint32_t peer,bool add) {
    struct Route { rt_msghdr h; sockaddr_in dst,gw,mask; } r={};
    const unsigned index=ifnet_index(device);
    if (!peer || !index || index>UINT16_MAX) return EINVAL;
    r.h.rtm_msglen=sizeof r;
    r.h.rtm_version=RTM_VERSION;
    r.h.rtm_type=add ? RTM_ADD : RTM_DELETE;
    r.h.rtm_flags=RTF_UP|RTF_GATEWAY|RTF_STATIC|RTF_IFSCOPE;
    r.h.rtm_addrs=RTA_DST|RTA_GATEWAY|RTA_NETMASK;
    r.h.rtm_index=uint16_t(index);
    r.dst.sin_len=sizeof r.dst;
    r.dst.sin_family=AF_INET;
    r.gw=r.mask=r.dst;
    r.gw.sin_addr.s_addr=htonl(peer);
    socket_t so=nullptr;
    int rc=sock_socket(PF_ROUTE,SOCK_RAW,0,nullptr,nullptr,&so);
    if (rc) return rc;
    iovec io={&r,sizeof r};
    msghdr msg={};
    msg.msg_iov=&io; msg.msg_iovlen=1;
    size_t n=0;
    rc=sock_send(so,&msg,MSG_DONTWAIT,&n);
    sock_close(so);
    return rc ? rc : n==sizeof r ? 0 : EIO;
}

struct Fetch {
    enum Phase { Idle, Resolve, Connect, Send, Read, Done } phase;
    uint32_t gateway,local;
    uint64_t deadline;
    ZornMpss::Web dns;
    socket_t so;
    unsigned used;
    uint8_t buffer[1536];

    void finish() {
        if (so) sock_close(so);
        so=nullptr;
        phase=Done;
        bzero(buffer,sizeof buffer);
    }
    void stop() {
        finish();
        if (gateway) scopedRoute(gateway,false);
        gateway=local=0;
    }
    int openPeer(uint32_t ip,uint16_t port) {
        unsigned index=ifnet_index(device);
        if (!index || !ip) return EINVAL;
        int rc=sock_socket(AF_INET,port==53 ? SOCK_DGRAM : SOCK_STREAM,0,nullptr,nullptr,&so);
        if (rc) return rc;
        rc=sock_setsockopt(so,IPPROTO_IP,IP_BOUND_IF,&index,sizeof index);
        if (rc) return rc;
        sockaddr_in a={};
        a.sin_len=sizeof a; a.sin_family=AF_INET;
        a.sin_addr.s_addr=htonl(local);
        auto *addr=reinterpret_cast<sockaddr *>(&a);
        if ((rc=sock_bind(so,addr))) return rc;
        a.sin_addr.s_addr=htonl(ip); a.sin_port=htons(port);
        return sock_connect(so,addr,MSG_DONTWAIT);
    }
    int sendBytes(void *data,size_t size) {
        iovec io={data,size};
        msghdr msg={};
        msg.msg_iov=&io; msg.msg_iovlen=1;
        size_t n=0;
        int rc=sock_send(so,&msg,MSG_DONTWAIT,&n);
        return rc ? rc : n==size ? 0 : EIO;
    }
    int begin(uint32_t src,uint32_t peer,uint32_t resolver) {
        int rc=scopedRoute(peer,true);
        if (rc) return rc;
        gateway=peer;
        local=src;
        if ((rc=openPeer(resolver,53))) return rc;
        dns.begin(uint16_t(mach_absolute_time()));
        clock_interval_to_deadline(15000,kMillisecondScale,&deadline);
        phase=Resolve;
        used=0;
        return sendBytes(dns.question,sizeof dns.question);
    }
    int poll(unsigned &status,unsigned &body) {
        if (phase==Idle || phase==Done) return 0;
        if (mach_absolute_time()>=deadline) return ETIMEDOUT;
        if (phase==Connect) {
            if (!sock_isconnected(so)) return 0;
            phase=Send;
        }
        if (phase==Send) {
            char get[]="GET / HTTP/1.1\r\nHost: example.com\r\nConnection: close\r\n\r\n";
            int rc=sendBytes(get,sizeof get-1);
            if (rc) return rc;
            phase=Read;
        }
        iovec io={buffer+used,sizeof buffer-used};
        msghdr msg={};
        msg.msg_iov=&io; msg.msg_iovlen=1;
        size_t n=0;
        int rc=sock_receive(so,&msg,MSG_DONTWAIT,&n);
        if (rc==EWOULDBLOCK) return 0;
        if (rc || !n || n>sizeof buffer-used) return rc ? rc : EIO;
        if (phase==Resolve) {
            const auto ip=dns.answer(buffer,unsigned(n));
            if (!ip) return EINVAL;
            sock_close(so); so=nullptr;
            rc=openPeer(ip,80);
            if (rc && rc!=EINPROGRESS) return rc;
            phase=Connect;
            return 0;
        }
        used+=unsigned(n);
        for (unsigned i=4;i<used;++i) {
            if (__builtin_memcmp(buffer+i-4,"\r\n\r\n",4)) continue;
            status=dns.response(buffer,used);
            body=used-i;
            if (!status) return EINVAL;
            // Headers and the first byte of the body may be split across
            // TCP segments. Do not close a successful response too early.
            if (!body && status>=200 && status<300) {
                status=0;
                return used==sizeof buffer ? EMSGSIZE : 0;
            }
            return 0;
        }
        return used==sizeof buffer ? EMSGSIZE : 0;
    }
};
static Fetch fetch;
