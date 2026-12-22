// SPDX-License-Identifier: BSD-2-Clause-Patent
// linux-msm/diag router/peripheral-qrtr.c and diag_cntl.c. No command,
// DCI or NV endpoint. Only legacy error/fatal messages from boot services.
// Retain counts only. Never forward strings, arguments, hashes or timestamps.
constexpr uint32_t diagControl=0x4007, diagData=0x4008;
unsigned diagClass(unsigned id) {
    switch (id) {
    case 14: case 52: case 95: return 1; // RF, MBP_RF, ADIE
    case 0: case 3: case 7: case 8: case 92: case 100: case 11: case 22: case 32: case 79: case 93: return 2; // boot, DSP, power
    case 9: case 33: case 94: case 102: case 103: return 3; // storage
    case 91: case 99: return 4; // MCFG, policy
    case 5: case 15: case 20: case 90: return 5; // CM, SD, MMOC, QMI
    default: return 0;
    }
}

// diag_cntl_process_diag_id. APPS reserves ID 1. A bounded session table
// makes duplicate registration by the same process idempotent. Names stay
// on this QRTR edge and never enter the log or any diagnostic data frame.
void diagDomain(Link &l,QcomQrtr *router,uint32_t from,const uint8_t *p,unsigned len) {
    auto &d=l.diag;
    if (from!=d.peer || !(d.features&0x8000) || len<10 || l.pending>=kDepth-1) return;
    const auto version=word(p);
    if (!version || version>3) return;
    unsigned at=8;
    if (version>=2 && (d.features&0x80000)) {
        if (len<12 || word(p+8)>len-12) return;
        at=12+word(p+8);
    }
    const unsigned size=len-at;
    if (size<2 || size>64 || p[len-1]) return;
    for (unsigned i=at;i<len-1;++i) if (p[i]<32 || p[i]>126) return;
    unsigned id=version==3 ? word(p+4) : 2;
    if (id<2 || id>255) return;
    unsigned used=0;
    bool found=false;
    for (unsigned j=0;j<d.domains;++j) {
        const auto &e=d.domain[j];
        if (size==e.length && !memcmp(p+at,e.name,size)) {
            if (version==3 && id!=e.id) return;
            id=e.id;
            found=true;
            break;
        }
        if (e.id<32) used|=1u<<e.id;
    }
    if (version!=3 && !found) while (used&(1u<<id)) ++id;
    unsigned slot=0;
    for (;slot<d.domains;++slot) if (d.domain[slot].id==id) break;
    if (slot==8) return;
    auto &e=d.domain[slot];
    if (slot<d.domains && (size!=e.length || memcmp(p+at,e.name,size))) return;
    uint8_t reply[80]={33,0,0,0,uint8_t(8+size),0,0,0,1,0,0,0,uint8_t(id)};
    memcpy(reply+16,p+at,size);
    if (qcom_qrtr_send_data(router,diagControl,router->remote_node,from,reply,16+size)) return;
    if (slot==d.domains) {
        e.id=uint8_t(id);
        e.length=uint8_t(size);
        memcpy(e.name,p+at,size);
        ++d.domains;
    }
}

void diagRequest(void *ctx,QcomQrtr *router,uint32_t port,uint32_t node,
                 uint32_t from,const uint8_t *p,uint32_t n) {
    auto &l=*static_cast<Link *>(ctx);
    auto &d=l.diag;
    if (l.stopping || !l.storage || !l.storage->shadowSource || !router->hello_received ||
        node!=router->remote_node || !from || from==QCOM_QRTR_PORT_CTRL) return;
    if (port==diagControl) {
        ++d.control;
        bool first=true;
        while (n>=8) {
            const unsigned type=word(p), len=word(p+4);
            p+=8; n-=8;
            if (d.control<=3 && first)
                mpssLog("K80 MPSS diag type=%u bytes=%u remaining=%u\n",type,len,n);
            first=false;
            if (len>n) return;
            if (type==8 && !d.peer && len>=5 && word(p) && word(p)<=len-4) {
                // Feature negotiation, common masks, AP framing, QRTR.
                // The peripheral may advertise fewer than four bytes.
                // Intersect as linux-msm does. QRTR data is framed separately.
                unsigned features=(p[4] | (word(p)>1 ? unsigned(p[5])<<8 : 0) |
                                    (word(p)>2 ? unsigned(p[6])<<16 : 0)) & 0x8a043u;
                if (!(features&0x8000)) features&=~0x80000u;
                if (!(features&1) || l.pending>kDepth-6) return;
                uint8_t reply[18]={8,0,0,0,10,0,0,0,4,0,0,0,uint8_t(features),uint8_t(features>>8),uint8_t(features>>16)};
                if (qcom_qrtr_send_data(router,port,node,from,reply,sizeof reply)) return;
                d.peer=from;
                d.features=features;
                d.domains=0;
                constexpr unsigned count=121, bytes=11+4*count;
                uint8_t mask[8+bytes]={11,0,0,0,uint8_t(bytes),uint8_t(bytes>>8),0,0,
                    1,3,0,0,0,count-1,0,count,0,0,0};
                for (unsigned i=0;i<count;++i)
                    if (diagClass(i)) mask[19+4*i]=0x18;
                // linux-msm diag_cntl_set_diag_mode and streaming mode v1.
                const uint8_t realtime[44]={3,0,0,0,36,0,0,0,1,0,0,0,1,0,0,0,1};
                const uint8_t stream[14]={17,0,0,0,6,0,0,0,1};
                if (queueDatagram(l,*router,from,port,mask,sizeof mask) &&
                    !qcom_qrtr_send_data(router,port,node,from,realtime,sizeof realtime) &&
                    !qcom_qrtr_send_data(router,port,node,from,stream,sizeof stream))
                    mpssLog("K80 MPSS diag error mask queued features=%x\n",features);
            } else if (type==33) diagDomain(l,router,from,p,len);
            n-=len; p+=len;
        }
        return;
    }
    if (port!=diagData || !d.peer) return;
    while (n>=5) {
        const unsigned len=p[2]+(unsigned(p[3])<<8);
        if (p[0]!=0x7e || p[1]!=1 || len>n-5 || p[4+len]!=0x7e) {++d.invalid;return;}
        const auto *m=p+4;
        ++d.frames;
        if (len>=20 && (m[0]==121 || m[0]==146 || m[0]==153) && (word(m+16)&0x18)) {
            const unsigned id=m[14]+(unsigned(m[15])<<8);
            const unsigned category=diagClass(id);
            if (category && ++d.errors[category]==1)
                mpssLog("K80 MPSS diag error group=%u ssid=%u\n",category,id);
        }
        n-=5+len; p+=5+len;
    }
    if (n) ++d.invalid;
}
