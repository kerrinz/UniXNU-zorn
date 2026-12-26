// SPDX-License-Identifier: BSD-2-Clause-Patent
// Owned exclusively by the transport worker. Separate from LPASS IPCRTR.
#ifdef ZORN_QCOM_BASEBAND
extern "C" {
int coachz_baseband_enabled(void);
void coachz_baseband_configure(void (*)(uint32_t, uint32_t, uint32_t, const void *, uint32_t), void (*)(uint32_t));
void coachz_baseband_new_server(uint32_t, uint32_t, uint32_t, uint32_t);
void coachz_baseband_del_server(uint32_t, uint32_t, uint32_t);
int coachz_baseband_qrtr(uint32_t, uint32_t, uint32_t, const void *, uint32_t);
void coachz_baseband_poll(void);
void zorn_baseband_bootstage(unsigned);
void zorn_baseband_data_ready(void);
void coachz_baseband_report(unsigned);
}
#endif

namespace ModemRouter {
constexpr unsigned kIntent = 0x4400, kCount = 10;
#ifdef ZORN_QCOM_BASEBAND
constexpr unsigned kDepth = 64;
#else
constexpr unsigned kDepth = 16;
#endif
// Select a single WDS owner before processing the first QRTR announcement.
enum class DataOwner { Scoped, System, CommCenter };
constexpr DataOwner dataOwner(bool system, bool bridge) {
    return system ? DataOwner::System : bridge ? DataOwner::CommCenter : DataOwner::Scoped;
}
// UniXNU coachz_bb_qmux.h (patched for Zorn) assigns 128 client slots starting at 0x4100.
constexpr uint32_t ccBase = 0x4100, ccEnd = ccBase + 128;
static_assert(ccEnd <= ZornMpss::Tftp::portBase, "QMUX overlaps TFTP transfer ports");
constexpr bool ccPort(uint32_t port) { return port >= ccBase && port < ccEnd; }
struct Request {
    uint32_t service, client;
    uint16_t message;
};
constexpr Request requests[] = {{11, 0x4010, 0x2f}, {3, 0x4011, 0x24}, {1, 0x4012, 0x22},
                                {11, 0x4014, 0x47}, {3, 0x4015, 0x21},
                                {66, 0x4016, 0x20}, {66, 0x4017, 0x20}, {43, 0x4018, 0x25},
                                {11, 0x4019, 0x2e}, {3, 0x4011, 0x4f},
                                {2, 0x401b, 0x2d}, {2, 0x401b, 0x2e}, {11, 0x401d, 0x38},
                                {49, 0x401e, 0x21}, {47, 0x4020, 0x20},
                                {26, 0x4021, 0x20}, {1, 0x4022, 0xa2}, {1, 0x4022, 0x20},
                                {1, 0x4022, 0x2d}, {36, 0x4023, 0x22}, {36, 0x4024, 0x22},
                                {2, 0x4026, 0x1}, {3, 0x4011, 0x34},
                                {3, 0x4011, 0x22}, {2, 0x401b, 0x54}, {3, 0x4011, 0x45},
                                {2, 0x401b, 0x20}, {2, 0x401b, 0x45}, {3, 0x4011, 0x4d}};
constexpr unsigned platformQuery=19, softwareQuery=20, eventQuery=21, selectionQuery=22, registerQuery=23;
constexpr unsigned dmsBindQuery=24, nasBindQuery=25, capabilitiesQuery=26;
constexpr unsigned bandQuery=27, systemQuery=28;
constexpr unsigned ipaInitQuery = 13;
constexpr unsigned provisionQuery = 12;
constexpr unsigned modeQuery = 10, onlineQuery = 11;
constexpr unsigned uimEvents = 8, signalQuery = 9;
constexpr unsigned rootQuery = 5, oemQuery = 6, powerQuery = 7;
constexpr unsigned cardQuery = 0, servingQuery = 1, slotQuery = 3, scanQuery = 4;
constexpr unsigned requestCount = sizeof(requests)/sizeof(requests[0]);
constexpr unsigned dpmQuery = 14, wdaQuery = 15, bindQuery = 16, startQuery = 17, settingsQuery = 18;
// NAS Get Serving System TLV 0x10. Unknown and conflicting values
// must never be mistaken for a home network.
enum class Roaming : unsigned { Away = 0, Home = 1, Unknown = 2 };
Roaming roamingIndicator(const QcomQmiMessage &m) {
    Roaming state = Roaming::Unknown;
    for (uint32_t pos = 0; pos < m.length;) {
        if (m.length-pos < 3) return Roaming::Unknown;
        const auto *p = m.tlvs+pos;
        const uint32_t n = p[1] | (uint32_t(p[2]) << 8);
        if (n > m.length-pos-3) return Roaming::Unknown;
        if (*p == 0x10) {
            if (n != 1 || p[3] > 1 || state != Roaming::Unknown) return Roaming::Unknown;
            state = Roaming(p[3]);
        }
        pos += n+3;
    }
    return state;
}
// NAS Get Signal Info. Ignore unavailable measurements, including
// INT16_MIN. Zero denotes an absent measurement in the summary.
bool signalPower(const QcomQmiMessage &m, int &lte, int &nr) {
    lte = nr = 0;
    uint32_t n = 0;
    auto decode = [](const uint8_t *p) {
        const int value = int16_t(p[0] | (unsigned(p[1]) << 8));
        return value < 0 && value >= -160 ? value : 0;
    };
    if (const auto *p = qcom_qmi_tlv(&m,0x14,&n)) {
        if (n != 6) return false;
        lte = decode(p+2);
    }
    if (const auto *p = qcom_qmi_tlv(&m,0x17,&n)) {
        if (n != 4) return false;
        nr = decode(p);
    }
    return true;
}
struct Query {
    uint32_t node, port;
    uint64_t deadline, freshUntil;
    uint16_t txn;
    unsigned attempts;
    bool inserted, usimReady, canEnable, online, home, accepted;
    bool offline, bootWait, tryLow, lowAccepted;
    bool queued, waiting, done, refresh, legacyEvent, servingKnown, registered;
};
constexpr uint32_t ssctlService = 43, ssctlInstance = 0x1202, ssctlClient = 0x4013;
struct Shutdown {
    Query request;
    bool accepted, ready;
};
struct Packet { uint32_t bytes; uint8_t data[ZornMpss::Tftp::blockMax+36]; };
struct NetworkSettings {
    uint32_t address, gateway, mask, dns, mtu;
    uint8_t ipv6[16], dns6[16], prefix;
    bool has6;
};
// ipa_qmi_service_v01.h and ipa3_handle_install_filter_rule_req.
// Receive the peripheral configuration and UL rules into session memory.
// Rule delivery and the later hardware installation notification are
// different operations. Never synthesize the latter.
struct IpaPolicy {
    static constexpr unsigned maxRules=64, ruleBytes=173, idOffset=168;
    uint32_t peripheral, limits[7];
    uint8_t pending[1+maxRules*ruleBytes+2*(4+maxRules*4)+3];
    unsigned length, notifications;
};
struct Link {
    IpaPolicy policy;
    NetworkSettings network;
    QcomGlink glink;
    QcomGlinkChannel *channel;
    QcomQrtr router;
    // The linked Houji codec has four local slots. Keep its ABI intact.
    QcomQrtr fileRouter;
    struct {
        unsigned peer,features,control,frames,invalid,errors[6],domains;
        struct { uint8_t id,length,name[64]; } domain[8];
    } diag;
    ZornMpss::Tftp files;
    unsigned fileReads, fileWrites;
    uint32_t healthPeer;
    unsigned healthRegistrations, powerIndications;
    bool healthQueued, healthSent, healthDone;
    ZornMpss::Rmtfs *storage;
    unsigned requests, rejected, replies, portDrops, sizeQueries, heapDenied, locatorMisses;
    Packet queue[kDepth];
    unsigned first, pending;
    uint32_t services, locatorAnswers, ipaNode, ipaPort;
    uint32_t ipaSubscriber, locatorKinds;
    unsigned ipaRegistrations, ipaNotifications;
    unsigned (*ipaInit)(uint8_t *,unsigned,uint16_t);
    unsigned (*ipaComplete)(uint8_t *,unsigned,uint16_t);
    bool ipaInitSent, ipaAccepted, ipaUcReady, ipaIndQueued, ipaReady;
    Query queries[requestCount];
    Shutdown shutdown;
    bool repliesFromRam, stopping, scanSent, wdsStarted, dataSetup, adspUp, leftBootMode;
    DataOwner owner;
    bool wdsSuspended, ccConfigured, ccWdsBound;
    unsigned ccWdsReconnects;
#ifdef ZORN_QCOM_BASEBAND
    uint64_t ccNextReport;
    uint32_t ccStartSec, ccTxSent, ccRxDelivered, ccServersForwarded;
#endif
    unsigned announcements, unsupported, clientHandled, clientOther;
    uint32_t announced[4];
    uint16_t transaction;
    uint8_t intents[kIntent * kCount];
};
Link *link;

// Only the transport worker updates the QRTR peers and these snapshots.
// Match QcomSdx70Baseband's 5 s readback and 10 s expiry. An MPSS that
// has entered RF low power can still have a live firmware control plane.
constexpr uint8_t wdsMux(const Link &l) {
    return l.owner == DataOwner::CommCenter ? 2u : 1u;
}

bool ccReady(const Link &l, uint64_t now) {
    const auto &mode = l.queries[modeQuery];
    return l.owner == DataOwner::CommCenter && !l.stopping && l.storage &&
        l.router.hello_received && l.ipaReady && l.dataSetup && mode.accepted &&
        mode.node == l.router.remote_node && mode.port && now < mode.freshUntil;
}

bool ccDataAllowed(const Link &l, uint64_t now) {
    const auto &nas = l.queries[servingQuery];
    return l.ccConfigured && ccReady(l, now) && l.queries[modeQuery].online &&
        l.queries[cardQuery].usimReady && nas.node == l.router.remote_node &&
        nas.port && nas.registered && nas.online && nas.home && now < nas.freshUntil;
}

uint32_t word(const uint8_t *p) {
    return p[0] | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

int queuePacket(void *ctx, const uint8_t *p, uint32_t n) {
    auto &l = *static_cast<Link *>(ctx);
    if (l.pending == kDepth || n > sizeof(l.queue[0].data)) return -1;
    Packet &msg = l.queue[(l.first + l.pending) % kDepth];
    memcpy(msg.data, p, n);
    msg.bytes = n;
    ++l.pending;
    return 0;
}

#include "ZornMpssImsDcm.inc"

// K80 service registry metadata from modemfirmware_a (modemr, modemuo)
// and modem_a (adspr, adsps, adspua, battmgr). The shared codec
// includes tms/servreg for each domain. Do not log client payloads.
constexpr uint32_t locatorPort = 0x4001;
// ipa_qmi.c: service 49, modem instance 2, version 1.
constexpr uint32_t ipaService = 0x31, ipaInstance = 0x201;
constexpr const char *gpsServices[] = {"gps/gps_service", nullptr};
constexpr const char *oemServices[] = {"oempd/srv1", nullptr};
constexpr const char *audioServices[] = {"avs/audio", nullptr};
constexpr QcomPdDomain domains[] = {
    {"msm/modem/root_pd", 180, gpsServices},
    {"msm/modem/oem_pd", 180, oemServices},
    {"msm/adsp/root_pd", 74, nullptr},
    {"msm/adsp/sensor_pd", 74, nullptr},
    {"msm/adsp/audio_pd", 74, audioServices},
    {"msm/adsp/charger_pd", 74, nullptr},
};

template<unsigned N>
unsigned routeClass(const uint8_t *value, unsigned length, const char *const (&names)[N]) {
    if (!value) return 0;
    while (length && !value[length-1]) --length;
    for (unsigned i = 0; i < N; ++i) {
        unsigned j = 0;
        while (j < length && names[i][j] && names[i][j] == value[j]) ++j;
        if (j == length && !names[i][j]) return i+1;
    }
    return 0;
}

unsigned channelClass(const QcomGlink &g) {
    constexpr const char *names[] = {"DS","DATA40_CNTL","DATA1","DATA4","DATA11",
                                      "QMC_DMA_LINE","QMC_CMA_LINE","DIAG","DIAG_CNTL","SSM_RTR_MODEM_APPS"};
    unsigned n = 0;
    while (n < sizeof(g.last_unknown) && g.last_unknown[n]) ++n;
    return routeClass(reinterpret_cast<const uint8_t *>(g.last_unknown),n,names);
}

void locator(void *ctx, QcomQrtr *router, uint32_t port, uint32_t node, uint32_t from,
             const uint8_t *data, uint32_t size) {
    if (!router->hello_received || node != router->remote_node ||
        !from || from == QCOM_QRTR_PORT_CTRL || size < QCOM_QMI_HEADER ||
        size != QCOM_QMI_HEADER + (data[5] | uint32_t(data[6]) << 8)) return;
    uint8_t response[512 - QCOM_QRTR_HEADER];
    const auto length = qcom_servloc_answer(domains, sizeof(domains)/sizeof(domains[0]),
                                            data, size, response, sizeof(response));
    static unsigned servlocLogs;
    if (servlocLogs < 16u) {
        char safeName[49];
        unsigned sLen = 0;
        QcomQmiMessage req = {};
        if (!qcom_qmi_parse(data, size, &req)) {
            uint32_t nbytes = 0;
            const auto *nptr = qcom_qmi_tlv(&req, 1, &nbytes);
            while (nbytes && nptr && !nptr[nbytes - 1]) --nbytes;
            if (nbytes > 48u) nbytes = 48u;
            for (unsigned i = 0; nptr && i < nbytes; ++i) {
                const uint8_t c = nptr[i];
                safeName[sLen++] = (c >= 0x20u && c < 0x7fu) ? char(c) : '?';
            }
        }
        if (!sLen) safeName[sLen++] = '?';
        safeName[sLen] = 0;
        const unsigned total = (length >= 19 && response[14] == 0x10)
            ? (unsigned(response[17]) | (unsigned(response[18]) << 8)) : 0u;
        ++servlocLogs;
        mpssLog("K80 QRTR mpss servloc q=%s total=%u len=%u\n", safeName, total, length);
    }
    if (!length || qcom_qrtr_send_data(router, port, node, from, response, length)) return;
    auto &l = *static_cast<Link *>(ctx);
    constexpr const char *names[] = {"tms/servreg","gps/gps_service","oempd/srv1",
                                      "avs/audio","tms/pdr_enabled","kernel/elf_loader","wlan/fw","tms/pddump_disabled"};
    QcomQmiMessage request = {};
    if (!qcom_qmi_parse(data,size,&request)) {
        uint32_t bytes = 0;
        const auto *name = qcom_qmi_tlv(&request,1,&bytes);
        unsigned kind = routeClass(name,bytes,names);
        l.locatorKinds |= 1u << kind;
    }
    // The mandatory total_domains TLV follows the result in qcom_servloc_answer.
    if (length >= 19 && response[14] == 0x10 && !response[17] && !response[18])
        ++l.locatorMisses;
    if (++l.locatorAnswers == 1) mpssLog("K80 MPSS servloc first reply queued\n");
}

constexpr uint32_t storagePort = 0x4002;
void resetStorage(Link &l) {
    if (!l.storage) return;
    l.diag={};
    memset(&l.policy,0,sizeof l.policy);
    l.ipaSubscriber = l.healthPeer = 0;
    l.ipaUcReady = l.ipaReady = l.ipaIndQueued = false;
    l.healthQueued = false;
    l.storage->node = QCOM_QRTR_NODE_BROADCAST;
    for (auto &f : l.storage->files) {
        f.opened = false;
        f.error = 0;
    }
}

void storageRequest(void *ctx, QcomQrtr *router, uint32_t port, uint32_t node,
                    uint32_t from, const uint8_t *data, uint32_t size) {
    auto &l = *static_cast<Link *>(ctx);
    if (l.stopping || !l.storage || !router->hello_received || node != router->remote_node ||
        l.pending == kDepth) return;
    uint8_t response[25];
    const unsigned n = l.storage->request(node, from, data, size, response, sizeof(response));
    if (!n) return;
    ++l.requests;
    if (l.storage->shadowWrites && !l.repliesFromRam) {
        l.repliesFromRam = true;
        // The first flush may arrive after the initial registration window.
        // Recheck once and only reopen ONLINE on a change in capabilities.
        auto &caps=l.queries[capabilitiesQuery];
        if (caps.done && !caps.accepted && l.queries[modeQuery].offline &&
            l.queries[onlineQuery].done && !response[10]) {
            caps.done=false;
            caps.refresh=true;
            clock_interval_to_deadline(1000,kMillisecondScale,&caps.deadline);
        }
        mpssLog("K80 MPSS RMTFS first RAM write accepted\n");
    }
    if (response[10]) ++l.rejected;
    if (l.requests <= 8 || (response[10] && l.rejected <= 3))
        mpssLog("K80 MPSS RMTFS op=%u file=%u reason=%u del=%u\n", unsigned(response[3]),
                l.storage->lastFile,unsigned(l.storage->failure),l.portDrops);
    if (!qcom_qrtr_send_data(router, port, node, from, response, n)) ++l.replies;
}

// pineapple.dtsi memshare clients, heap_mem_ext_v01 QUERY_SIZE. There
// is no dynamic heap in this boot mode. Never lend the RMTFS/PAS windows.
constexpr uint32_t heapPort = 0x4003;
void heapRequest(void *ctx, QcomQrtr *router, uint32_t port, uint32_t node,
                 uint32_t from, const uint8_t *data, uint32_t size) {
    auto &l = *static_cast<Link *>(ctx);
    QcomQmiMessage m = {};
    if (!l.storage || !router->hello_received || node != router->remote_node ||
        !from || from == QCOM_QRTR_PORT_CTRL || l.pending == kDepth ||
        qcom_qmi_parse(data,size,&m) || m.type != QCOM_QMI_REQUEST ||
        m.length + QCOM_QMI_HEADER != size) return;
    // QMI_ERR_NOT_SUPPORTED for allocation/free, including legacy variants.
    uint8_t error = 94;
    if (m.message == 0x24) {
        ++l.sizeQueries;
        error = 1;
        uint32_t bytes = 0, procBytes = 0;
        const auto *id = qcom_qmi_tlv(&m,1,&bytes);
        const auto *proc = qcom_qmi_tlv(&m,0x10,&procBytes);
        if (id && bytes == 4 && ((!proc && m.length == 7) ||
            (proc && procBytes == 4 && !word(proc) && m.length == 14))) {
            if (l.sizeQueries<=3) mpssLog("K80 MPSS memshare client=%u\n",word(id));
            switch (word(id)) {
            case 0: case 2: error = 0; break; // Board declares zero bytes.
            case 1: case 5: case 6: error = 2; break; // No memory reserved.
            default: error = 41; break;
            }
        }
    }
    if (error) ++l.heapDenied;
    uint8_t reply[21] = {QCOM_QMI_RESPONSE,data[1],data[2],data[3],data[4],
                         uint8_t(error ? 7 : 14),0,2,4,0,uint8_t(error != 0),0,error,0,
                         0x10,4,0,0,0,0,0};
    qcom_qrtr_send_data(router,port,node,from,reply,error ? 14 : sizeof reply);
}

// K80 ipa_qmi.c server side only. A receipt is not an INIT_COMPLETE
// indication. Do not send INIT_MODEM_DRIVER until IPA/GSI is initialized.
constexpr uint32_t ipaHostPort = 0x4004;
void ipaRequest(void *ctx, QcomQrtr *router, uint32_t port, uint32_t node,
                uint32_t from, const uint8_t *data, uint32_t size) {
    auto &l = *static_cast<Link *>(ctx);
    QcomQmiMessage m = {};
    if (!l.storage || !router->hello_received || node != router->remote_node ||
        !from || from == QCOM_QRTR_PORT_CTRL || l.pending == kDepth ||
        qcom_qmi_parse(data,size,&m) || m.type != QCOM_QMI_REQUEST ||
        m.length + QCOM_QMI_HEADER != size) return;
    mpssLog("K80 MPSS ipa request msg=%x bytes=%u\n",unsigned(m.message),unsigned(m.length));
    if (m.message==0x27 || m.message==0x23 || m.message==0x24) {
        if (l.stopping || !l.ipaAccepted) return;
        const uint8_t *fields[32]={};
        unsigned seen=0;
        for (unsigned at=0;at<m.length;) {
            if (m.length-at<3) return;
            const auto *v=m.tlvs+at;
            const unsigned n=v[1]+(unsigned(v[2])<<8), key=v[0];
            if (n>m.length-at-3 || key>=32 || fields[key]) return;
            fields[key]=v+3;
            seen|=1u<<key;
            at+=3+n;
        }
        auto length=[&](unsigned key) {
            auto *v=fields[key];
            return v ? v[-2]+(unsigned(v[-1])<<8) : 0u;
        };
        auto array=[&](unsigned key,unsigned stride) {
            return length(key) && *fields[key]<=IpaPolicy::maxRules &&
                   length(key)==1+*fields[key]*stride;
        };
        auto &policy=l.policy;
        uint8_t reply[18+4*IpaPolicy::maxRules]={QCOM_QMI_RESPONSE,data[1],data[2],
                                                 data[3],data[4],7,0,2,4,0,0,0,0,0};
        unsigned bytes=14;
        if (m.message==0x27) {
            // K80 supplies the peripheral and DL/UL limits (0x15..1b).
            // These apply to peripheral offload, not to the AP QMAP pipe.
            if (seen!=0x0fe10000 || length(0x10)!=4) return;
            for (unsigned j=0;j<7;++j) if (length(0x15+j)!=4) return;
            policy.peripheral=word(fields[0x10]);
            for (unsigned j=0;j<7;++j) policy.limits[j]=word(fields[0x15+j]);
        } else if (m.message==0x23) {
            // K80 uses extended specs, optional XLAT and firewall indices.
            // The fixed-size nested arrays are part of the wire stride.
            if (seen&~0x00b00000u || !array(0x15,IpaPolicy::ruleBytes) ||
                (fields[0x14] && !array(0x14,4)) || (fields[0x17] && !array(0x17,4)) ||
                m.length>sizeof(policy.pending)) return;
            const auto *list=fields[0x15];
            const unsigned count=*list, idBytes=4*count;
            // As in Hakios ipa_host_receive, echo the IDs, not mux values.
            reply[14]=0x11;
            reply[15]=uint8_t(idBytes+1);
            reply[16]=uint8_t((idBytes+1)>>8);
            reply[17]=uint8_t(count);
            for (unsigned j=0;j<count;++j)
                memcpy(reply+18+j*4,list+1+j*IpaPolicy::ruleBytes+IpaPolicy::idOffset,4);
            bytes=18+idBytes;
            reply[5]=uint8_t(bytes-7);
            reply[6]=uint8_t((bytes-7)>>8);
            memset(policy.pending,0,sizeof policy.pending);
            memcpy(policy.pending,m.tlvs,m.length);
            policy.length=m.length;
        } else {
            if (length(1)!=4 || length(2)!=2 || !array(3,8)) return;
            ++policy.notifications;
        }
        if (!qcom_qrtr_send_data(router,port,node,from,reply,bytes))
            mpssLog("K80 MPSS ipa received=%x peripheral=%u rules=%u notices=%u\n",
                    unsigned(m.message),policy.peripheral,unsigned(reply[17]),policy.notifications);
        return;
    }
    if (m.message == 0x20) {
        // Newer modems append optional one-byte indication selectors.
        if (m.length > 128 || m.length % 4) return;
        unsigned seen = 0;
        for (unsigned at = 0; at < m.length; at += 4) {
            const auto *v = m.tlvs + at;
            if (v[0] < 0x10 || v[0] > 0x2f || v[1] != 1 || v[2] || v[3] > 1) return;
            const unsigned bit = 1u << (v[0]-0x10);
            if (seen & bit) return;
            seen |= bit;
        }
    } else if (m.message == 0x35) {
        if (m.length != 4 || m.tlvs[0] != 1 || m.tlvs[1] != 1 || m.tlvs[2]) return;
    } else return;
    const uint8_t receipt[] = {QCOM_QMI_RESPONSE,data[1],data[2],data[3],data[4],
                               7,0,2,4,0,0,0,0,0};
    if (qcom_qrtr_send_data(router,port,node,from,receipt,sizeof receipt)) return;
    if (m.message == 0x20) {
        l.ipaSubscriber = from;
        ++l.ipaRegistrations;
    } else {
        ++l.ipaNotifications;
        l.ipaUcReady = true;
    }
}

// Service port handles RRQ/WRQ only. Each transfer replies on its own port.
constexpr uint32_t filePort = 0x4005;
bool queueDatagram(Link &l,QcomQrtr &router,unsigned peer,unsigned src,const uint8_t *body,unsigned bytes) {
    // The shared QRTR codec has a 512-byte stack buffer. Assemble
    // larger TFTP and DIAG packets directly in the bounded GLINK queue.
    if (l.pending==kDepth || bytes>ZornMpss::Tftp::blockMax+4) return false;
    Packet &msg=l.queue[(l.first+l.pending)%kDepth];
    const uint32_t header[]={1,QCOM_QRTR_DATA,router.local_node,src,0,bytes,router.remote_node,peer};
    msg.bytes=32+((bytes+3)&~3u);
    memcpy(msg.data,header,32);
    memcpy(msg.data+32,body,bytes);
    for (unsigned j=32+bytes;j<msg.bytes;++j) msg.data[j]=0;
    ++l.pending;
    return true;
}

void fileRequest(void *ctx, QcomQrtr *router, uint32_t port, uint32_t node,
                 uint32_t from, const uint8_t *data, uint32_t size) {
    auto &l = *static_cast<Link *>(ctx);
    if (l.stopping || !l.storage || !router->hello_received || node != l.router.remote_node ||
        !from || from == QCOM_QRTR_PORT_CTRL || size < 4 || data[0] ||
        (data[1] != 1 && data[1] != 2)) return;
    const bool write = data[1] == 2;
    if (write) ++l.fileWrites;
    else ++l.fileReads;
    if (l.files.ram) {
        bool ok=l.files.handle(port,from,data,size,[&](unsigned src,const uint8_t *body,unsigned bytes) {
            return queueDatagram(l,*router,from,src,body,bytes);
        });
        if (!write && l.files.kind>=3 && l.files.kind<=8 && l.fileReads<=24)
            mpssLog("K80 MPSS tftp kind=%u options=%x bytes=%u block=%u win=%u ends=%u errors=%u\n",
                    l.files.kind,l.files.options,l.files.selectedBytes,l.files.selectedBlock,l.files.requestedWindow,
                    l.files.peerEnds,l.files.peerErrors);
        if (l.fileWrites+l.fileReads<=32)
            mpssLog("K80 MPSS tftp request wr=%u handled=%u accepted=%u/%u refused=%u phase=%u err=%u kind=%u\n",
                    unsigned(write),unsigned(ok),l.files.reads,l.files.writes,l.files.refused,l.files.phase,l.files.error,l.files.kind);
        return;
    }
    const uint8_t error[] = {0,5,0,uint8_t(write ? 2 : 1),0};
    qcom_qrtr_send_data(router,port,node,from,error,sizeof error);
}

#include "ZornMpssHealth.inc"
#include "ZornMpssDiag.inc"

void state(void *ctx, QcomGlinkChannel *, int up) {
    auto &l = *static_cast<Link *>(ctx);
    l.shutdown = {};
    l.leftBootMode=false;
    l.clientHandled = l.clientOther = 0;
    l.ipaNode = l.ipaPort = l.ipaSubscriber = 0;
    l.ipaAccepted = l.ipaReady = l.wdsStarted = l.wdsSuspended = l.dataSetup = l.ccWdsBound = false;
    l.ccWdsReconnects = 0;
    l.network = {};
    l.pending = l.first = l.services = l.locatorAnswers = 0;
    for (auto &q : l.queries) q = {};
    resetStorage(l);
    qcom_qrtr_init(&l.router, 1, queuePacket, ctx);
    qcom_qrtr_init(&l.fileRouter,1,queuePacket,ctx);
    if (up) {
        if (l.storage && qcom_qrtr_add_service(&l.fileRouter,4096,1,filePort,fileRequest,ctx)) return;
        if (l.storage && qcom_qrtr_add_service(&l.fileRouter,60,1,healthPort,healthRequest,ctx)) return;
        if (l.storage && l.storage->shadowSource) {
            if (qcom_qrtr_add_service(&l.fileRouter,4097,0,diagControl,diagRequest,ctx) ||
                qcom_qrtr_add_service(&l.fileRouter,4097,2,diagData,diagRequest,ctx)) return;
        }
        if (qcom_qrtr_add_service(&l.router, QCOM_SERVLOC_SERVICE, QCOM_SERVLOC_INSTANCE,
                                  locatorPort, locator, ctx)) return;
        if (l.storage && qcom_qrtr_add_service(&l.router, 14, 1, storagePort, storageRequest, ctx)) return;
        if (l.storage && qcom_qrtr_add_service(&l.router, 0x34, 0x101, heapPort, heapRequest, ctx)) return;
        if (l.storage && qcom_qrtr_add_service(&l.router, ipaService, 0x101, ipaHostPort, ipaRequest, ctx)) return;
        if (l.storage) {
            const int dcmRc = qcom_qrtr_add_service(&l.router, imsDcmService, imsDcmInstance,
                                                    imsDcmHostPort, imsDcmRequest, ctx);
            mpssLog("K80 MPSS IMSDCM add=%d service=0x%x port=0x%x\n",
                    dcmRc, imsDcmService, imsDcmHostPort);
        }
        qcom_qrtr_start(&l.router);
    } else {
        imsDcmReset();
    }
    mpssLog("K80 MPSS IPCRTR up=%d\n", up);
    if (up && zorn_adsp_notify_modem_up) zorn_adsp_notify_modem_up();
}

bool requestShutdown(Link &l) {
    const int index = qcom_qrtr_find_remote(&l.router, ssctlService);
    if (!l.router.hello_received || index < 0 || l.stopping) return false;
    const auto &remote = l.router.remote[index];
    if (remote.instance != ssctlInstance || !remote.port || remote.node != l.router.remote_node)
        return false;
    l.stopping = true;
    for (auto &q : l.queries) q = {};
    if (!++l.transaction) ++l.transaction;
    const uint8_t request[] = {0, uint8_t(l.transaction), uint8_t(l.transaction >> 8), 0x21, 0, 0, 0};
    if (qcom_qrtr_send_data(&l.router, ssctlClient, remote.node, remote.port, request, sizeof request))
        return false;
    auto &q = l.shutdown.request;
    q.node = remote.node;
    q.port = remote.port;
    q.txn = l.transaction;
    q.queued = true;
    return true;
}

// Xiaomi pdr_internal.h REGISTER_LISTENER / SET_ACK. The two paths
// belong to instance 180 in the stock modem service manifests.
unsigned domainMessage(uint8_t *p, unsigned index, uint16_t txn, const uint8_t *ack = nullptr) {
    const char *path = domains[index-rootQuery].domain;
    const unsigned n = index == rootQuery ? sizeof("msm/modem/root_pd")-1 : sizeof("msm/modem/oem_pd")-1;
    p[0] = 0; p[1] = uint8_t(txn); p[2] = uint8_t(txn >> 8);
    p[3] = ack ? 0x23 : 0x20; p[4] = p[6] = 0;
    p[5] = uint8_t(n + (ack ? 8 : 7));
    unsigned at = 7;
    if (!ack) { p[at++] = 1; p[at++] = 1; p[at++] = 0; p[at++] = 1; }
    p[at++] = ack ? 1 : 2; p[at++] = uint8_t(n); p[at++] = 0;
    memcpy(p+at,path,n);
    at += n;
    if (ack) {
        p[at++] = 2; p[at++] = 2; p[at++] = 0;
        p[at++] = ack[0]; p[at++] = ack[1];
    }
    return at;
}

// Xiaomi qcom_sysmon.c reports already running peers at sysmon_start.
// The initial SSR generation is zero. Fall back only on explicit failure.
bool sendAdspEvent(Link &l, Query &q) {
    const uint8_t event[] = {
        0,uint8_t(l.transaction),uint8_t(l.transaction >> 8),
        uint8_t(q.legacyEvent ? 0x23 : 0x25),0,uint8_t(q.legacyEvent ? 22 : 29),0,
        1,5,0,4,'a','d','s','p',
        2,4,0,1,0,0,0, // AFTER_POWERUP
        3,4,0,0,0,0,0, // transaction_id
        0x10,4,0,0,0,0,0 // FORCED
    };
    if (!q.legacyEvent)
        return !qcom_qrtr_send_data(&l.router,requests[powerQuery].client,q.node,q.port,event,sizeof event);
    uint8_t legacy[29];
    memcpy(legacy,event,22);
    memcpy(legacy+22,event+29,7);
    return !qcom_qrtr_send_data(&l.router,requests[powerQuery].client,q.node,q.port,legacy,sizeof legacy);
}

bool ipaIndication(const Packet &msg) {
    return msg.bytes >= 39 && word(msg.data+12) == ipaHostPort &&
           msg.data[32] == QCOM_QMI_INDICATION && msg.data[35] == 0x22;
}

void completeIpa(Link &l) {
    if (!l.ipaComplete || !l.ipaAccepted || !l.ipaUcReady || !l.ipaSubscriber ||
        l.ipaIndQueued || l.ipaReady || l.pending == kDepth || l.stopping) return;
    uint8_t wire[16];
    if (!++l.transaction) ++l.transaction;
    const unsigned n = l.ipaComplete(wire,sizeof wire,l.transaction);
    if (n && n <= sizeof wire && !qcom_qrtr_send_data(&l.router,ipaHostPort,
        l.router.remote_node,l.ipaSubscriber,wire,n)) l.ipaIndQueued = true;
}

void issueQueries(Link &l) {
    completeIpa(l);
    if (l.stopping) return;
    const bool cc = l.owner == DataOwner::CommCenter;
    for (unsigned i = 0; i < requestCount; ++i) {
        const auto &r = requests[i];
        // MPSS needs the same AP port, WDA and UIM bootstrap in both
        // modes. Only CommCenter may bind a mux or start a WDS call here.
        if (cc && i == 2) continue;
        if (cc && l.ccConfigured && (i == onlineQuery || i == registerQuery || i == scanQuery)) continue;
        Query &q = l.queries[i];
        int index = qcom_qrtr_find_remote(&l.router, r.service);
        if (!l.router.hello_received || index < 0) {
            q = {};
            continue;
        }
        const auto &server = l.router.remote[index];
        if (r.service==36 && (!l.storage || server.node!=l.router.remote_node ||
            !l.queries[cardQuery].usimReady || !l.queries[modeQuery].offline)) continue;
        if (i == powerQuery && (!l.adspUp || server.instance != ssctlInstance ||
            server.node != l.router.remote_node)) continue;
        if (r.service == 66 && (!l.storage || server.node != l.router.remote_node ||
            server.instance != 0xb401 || !l.locatorAnswers)) continue;
        if (q.port != server.port || q.node != server.node) {
            q = {};
            q.node = server.node;
            q.port = server.port;
        }
        if (!q.port || q.done || q.queued) continue;
        const bool bind = i == dmsBindQuery || i == nasBindQuery;
        if ((bind || i == capabilitiesQuery) && (!l.storage || q.node != l.router.remote_node)) continue;
        if (!bind && l.storage && (r.service == 2 || r.service == 3)) {
            const auto &subscription = l.queries[r.service == 2 ? dmsBindQuery : nasBindQuery];
            if (!subscription.done || !subscription.accepted || subscription.port != q.port || subscription.node != q.node) continue;
        }
        if (i == ipaInitQuery && !q.waiting &&
            (!l.ipaInit || l.ipaInitSent || !l.storage || server.node != l.router.remote_node ||
             server.instance != ipaInstance)) continue;
        if (i == provisionQuery) {
            if (q.waiting && mach_absolute_time() >= q.deadline) {
                q.waiting = false;
                q.done = true;
                mpssLog("K80 MPSS UIM provision timeout\n");
            }
            continue; // queued directly from validated card status
        }
        // Keep the initial status queries independent. A network scan is
        // expensive and is issued at most once per cold boot.
        if (i == slotQuery && !l.queries[cardQuery].attempts) continue;
        // Send the subscription before taking snapshots. A lost response
        // must not delay either query.
        if (i == cardQuery && !l.queries[uimEvents].attempts) continue;
        const auto &serving = l.queries[servingQuery];
        const auto &mode = l.queries[modeQuery];
        const bool ready = l.queries[cardQuery].usimReady;
        if (r.service == 2 && (!l.storage || server.node != l.router.remote_node)) continue;
        // PDC acknowledges the command before reporting its result.
        // Only the token-matched indications confirm active configurations.
        const bool pdc = mode.offline && qcom_qrtr_find_remote(&l.router,36)>=0;
        const bool configured = l.queries[platformQuery].accepted && l.queries[softwareQuery].accepted;
        if ((i == bandQuery || i == systemQuery) && !q.waiting &&
            (!l.storage || !ready || !configured || q.node != l.router.remote_node)) continue;
        if (i == onlineQuery && !q.waiting &&
            (!l.queries[cardQuery].inserted || l.rejected || !mode.canEnable || mode.waiting || mode.queued ||
             (pdc && (!configured || !l.queries[capabilitiesQuery].done || !l.queries[bandQuery].done)) ||
             mode.port != q.port || mode.node != q.node)) continue;
        // UniXNU QcomSdx70Baseband CommCenterPowerWake: MPSS can
        // start in mode 5. Request volatile LOW_POWER, then wait for
        // an actual mode 1 readback before sending ONLINE. Never wake
        // a modem returning to mode 5 later, or a stopping session.
        if (i == onlineQuery && !q.waiting) {
            if (mode.bootWait) {
                const auto &cap=l.queries[capabilitiesQuery];
                if (l.leftBootMode || !ready || !cap.done || !cap.accepted ||
                    !l.ipaReady || !l.dataSetup || q.lowAccepted || q.attempts>=3) continue;
                q.tryLow=true;
            } else if (!mode.offline) {
                q.tryLow=false;
            } else if (q.lowAccepted) continue;
        }
        if ((i == registerQuery || i == selectionQuery) && !q.waiting &&
            (!l.storage || server.node != l.router.remote_node || !ready ||
             !l.queries[cardQuery].inserted || serving.registered || l.rejected)) continue;
        if (i == registerQuery && !q.waiting &&
            (!mode.online || !l.queries[selectionQuery].done ||
             (l.queries[provisionQuery].attempts && !l.queries[provisionQuery].done))) continue;
        if (i == scanQuery && !q.waiting && (!ready || !mode.online || serving.attempts < 4)) continue;
        if (i == scanQuery && !q.waiting &&
            (l.scanSent || !serving.servingKnown || serving.registered || !l.storage)) continue;
        // Start one ordinary packet-data session after registration and the
        // IPA control plane are both ready. APN selection remains modem-side.
        if (i == settingsQuery && (!l.wdsStarted || l.wdsSuspended || !l.dataSetup || !l.ipaReady || (cc && !l.ccWdsBound))) continue;
        if (i == startQuery && (!l.ipaReady || !serving.registered ||
            !ready || !serving.home || !serving.online || !l.dataSetup ||
            (cc && (!mode.online || !l.ccWdsBound || !l.ccConfigured)) || l.wdsStarted || !l.storage)) continue;
        // The hardware and INIT_DRIVER are ready before the AP gets the
        // final UC notification. Port/format setup carries no user traffic.
        // WDS Start and DMA still require the completed handshake.
        if (i == bindQuery && (!l.ipaAccepted || !l.queries[wdaQuery].accepted ||
            (cc ? (!l.dataSetup || l.ccWdsBound || !l.ccConfigured) : l.dataSetup) || !l.storage)) continue;
        if (i == dpmQuery && (!l.ipaAccepted || l.dataSetup || !l.storage)) continue;
        if (i == wdaQuery && (!l.ipaAccepted || !l.queries[dpmQuery].accepted || l.dataSetup || !l.storage)) continue;
        if (i == signalQuery && !q.waiting && !serving.registered) continue;
        if (q.refresh) {
            if (mach_absolute_time() < q.deadline) continue;
            q.refresh = false;
        }
        if (q.waiting) {
            if (mach_absolute_time() < q.deadline) continue;
            q.waiting = false;
            if (i == servingQuery) q.home=false;
            if (bind || i == registerQuery || i == selectionQuery || i == startQuery || i == ipaInitQuery || i == scanQuery || i == powerQuery || i == onlineQuery || q.attempts >= 3) {
                mpssLog("K80 MPSS QMI timeout service=%u msg=%x\n", r.service, r.message);
                q.done = true;
                continue;
            }
        }
        if (!++l.transaction) ++l.transaction;
        if (i == dmsBindQuery || i == nasBindQuery) {
            // Only bind the local client. Primary is LE32 1 in DMS, byte 0 in NAS.
            const uint8_t width = i == dmsBindQuery ? 4 : 1;
            const uint8_t req[] = {0,uint8_t(l.transaction),uint8_t(l.transaction>>8),
                uint8_t(r.message),0,uint8_t(3+width),0,1,width,0,uint8_t(width==4),0,0,0};
            if (!qcom_qrtr_send_data(&l.router,r.client,q.node,q.port,req,10+width)) {
                q.txn=l.transaction;
                q.queued=true;
            }
            continue;
        }
        if (i == eventQuery) {
            // Subscribe to DMS operating-mode indications before changing RF state.
            const uint8_t req[] = {0,uint8_t(l.transaction),uint8_t(l.transaction>>8),1,0,4,0,
                                   0x14,1,0,1};
            if (!qcom_qrtr_send_data(&l.router,r.client,q.node,q.port,req,sizeof req)) {
                q.txn=l.transaction;
                q.queued=true;
            }
            continue;
        }
        if (i == registerQuery) {
            // Hakios/QMI NAS automatic registration after UIM provisioning.
            // This only asks the modem to begin registration for this boot.
            const uint8_t req[] = {0,uint8_t(l.transaction),uint8_t(l.transaction>>8),
                                   0x22,0,4,0,1,1,0,1};
            if (!qcom_qrtr_send_data(&l.router,r.client,q.node,q.port,req,sizeof req)) {
                q.txn=l.transaction;
                q.queued=true;
            }
            continue;
        }
        if (r.service==36) {
            // PDC Get Selected Config only. Do not select, load or activate.
            const uint8_t req[]={0,uint8_t(l.transaction),uint8_t(l.transaction>>8),0x22,0,14,0,
                1,4,0,uint8_t(i==softwareQuery),0,0,0,
                0x10,4,0,uint8_t(l.transaction),uint8_t(l.transaction>>8),0,0};
            if (!qcom_qrtr_send_data(&l.router,r.client,q.node,q.port,req,sizeof req)) {
                q.txn=l.transaction;
                q.queued=true;
            }
            continue;
        }
        if (i == ipaInitQuery) {
            uint8_t wire[192];
            const auto n = l.ipaInit(wire,sizeof wire,l.transaction);
            if (!n || n > sizeof wire) { q.done = true; continue; }
            if (!qcom_qrtr_send_data(&l.router,r.client,q.node,q.port,wire,n)) {
                q.queued = true;
                q.txn = l.transaction;
            }
            continue;
        }
        if (i == powerQuery) {
            if (sendAdspEvent(l,q)) {
                q.txn = l.transaction;
                q.queued = true;
            }
            continue;
        }
        if (r.service == 66) {
            uint8_t listener[48];
            const unsigned size = domainMessage(listener,i,l.transaction);
            if (!qcom_qrtr_send_data(&l.router,r.client,q.node,q.port,listener,size)) {
                q.txn = l.transaction;
                q.queued = true;
            }
            continue;
        }
        // Subscribe on a separate port so indications never consume a poll.
        if (i == uimEvents) {
            const uint8_t events[] = {0,uint8_t(l.transaction),uint8_t(l.transaction >> 8),
                                      0x2e,0,7,0,1,4,0,0x11,0,0,0};
            if (!qcom_qrtr_send_data(&l.router,r.client,q.node,q.port,events,sizeof events)) {
                q.txn = l.transaction;
                q.queued = true;
            }
            continue;
        }
        const bool payload = i == scanQuery || i == onlineQuery;
        if (i == dpmQuery) {
            const uint8_t req[] = {0,uint8_t(l.transaction),uint8_t(l.transaction>>8),0x20,0,20,0,
                                   0x11,17,0,1,4,0,0,0,1,0,0,0,
                                   ZornMpss::gsiChannels[2].pipe,0,0,0,ZornMpss::gsiChannels[3].pipe,0,0,0};
            if (qcom_qrtr_send_data(&l.router,r.client,q.node,q.port,req,sizeof req)) continue;
            q.txn=l.transaction; q.queued=true; continue;
        }
        if (i == wdaQuery) {
            const uint8_t req[] = {0,uint8_t(l.transaction),uint8_t(l.transaction>>8),0x20,0,46,0,
                0x11,4,0,2,0,0,0, 0x12,4,0,9,0,0,0, 0x13,4,0,9,0,0,0,
                0x15,4,0,32,0,0,0, 0x16,4,0,0,0x80,0,0, 0x17,8,0,4,0,0,0,1,0,0,0};
            if (qcom_qrtr_send_data(&l.router,r.client,q.node,q.port,req,sizeof req)) continue;
            q.txn=l.transaction; q.queued=true; continue;
        }
        if (i == bindQuery) {
            const uint8_t req[] = {0,uint8_t(l.transaction),uint8_t(l.transaction>>8),0xa2,0,15,0,
                0x11,1,0,wdsMux(l), 0x10,8,0,4,0,0,0,1,0,0,0};
            if (qcom_qrtr_send_data(&l.router,r.client,q.node,q.port,req,sizeof req)) continue;
            q.txn=l.transaction; q.queued=true; continue;
        }
        if (i == settingsQuery) {
            // WDS Get Current Settings: DNS, address, gateway, MTU, family.
            const uint8_t req[] = {0,uint8_t(l.transaction),uint8_t(l.transaction>>8),
                                   0x2d,0,7,0,0x10,4,0,0x10,0xa3,0,0};
            if (qcom_qrtr_send_data(&l.router,r.client,q.node,q.port,req,sizeof req)) continue;
            q.txn=l.transaction; q.queued=true; continue;
        }
        if (i == startQuery) {
            // WDS Start Network Interface with explicit IPv4 preference (TLV 0x19).
            // APN selection remains modem-side from the active subscription.
            const uint8_t start[] = {0, uint8_t(l.transaction), uint8_t(l.transaction >> 8),
                                     0x20, 0, 4, 0, 0x19, 1, 0, 4};
            if (qcom_qrtr_send_data(&l.router, r.client, q.node, q.port, start, sizeof start)) continue;
            q.txn = l.transaction;
            q.queued = true;
            continue;
        }
        // DMS Set Operating Mode TLV 1, ONLINE (0).
        // NAS Network Scan TLV 0x10, LTE and NR. No registration request.
        const uint8_t request[] = {0, uint8_t(l.transaction), uint8_t(l.transaction >> 8),
                                   uint8_t(r.message), uint8_t(r.message >> 8),
                                   uint8_t(payload ? 4 : 0), 0,
                                   uint8_t(i == onlineQuery ? 1 : 0x10),
                                   1, 0, uint8_t(i == onlineQuery ? unsigned(q.tryLow) : 0x14)};
        if (qcom_qrtr_send_data(&l.router, r.client, q.node, q.port, request,
                                payload ? sizeof request : QCOM_QMI_HEADER)) continue;
        q.txn = l.transaction;
        q.queued = true;
    }
}

// A DEL_SERVER may invalidate packets while GLINK is waiting for a TX intent.
Query *queuedQuery(Link &l, const Packet &msg) {
    const auto *p = msg.data;
    if (msg.bytes < 39) return nullptr;
    if (word(p+8) != 1u) return nullptr;
    if (word(p+12) == ssctlClient) {
        auto &q = l.shutdown.request;
        return q.queued && q.node == word(p+24) && q.port == word(p+28) &&
               q.txn == (p[33] | uint16_t(p[34]) << 8) ? &q : nullptr;
    }
    for (unsigned i = 0; i < requestCount; ++i) {
        Query &q = l.queries[i];
        if (q.queued && requests[i].client == word(p+12) && q.node == word(p+24) &&
            q.port == word(p+28) && q.txn == (p[33] | uint16_t(p[34]) << 8)) return &q;
    }
    return nullptr;
}

// Unmatched client requests can be obsolete after DEL_SERVER. Server
// responses have no client Query and remain queued until BYE or link loss.
bool stalePacket(const Packet &msg, const Query *q) {
    if (msg.bytes >= QCOM_QRTR_HEADER && word(msg.data+8) != 1u) return false;
    if (msg.bytes >= 39 && word(msg.data+4) == QCOM_QRTR_DATA &&
        (word(msg.data+12) == requests[rootQuery].client ||
         word(msg.data+12) == requests[oemQuery].client) && msg.data[35] == 0x23) return false;
    return !q && msg.bytes >= QCOM_QRTR_HEADER && word(msg.data+4) == QCOM_QRTR_DATA &&
           word(msg.data+12) != locatorPort && word(msg.data+12) != storagePort &&
           word(msg.data+12) != heapPort && word(msg.data+12) != ipaHostPort &&
           word(msg.data+12) != imsDcmHostPort && !imsDcmWdsPort(word(msg.data+12)) &&
#ifdef ZORN_QCOM_BASEBAND
           !ccPort(word(msg.data+12)) &&
#endif
           !ZornMpss::Tftp::port(word(msg.data+12)) && word(msg.data+12) != filePort && word(msg.data+12) != healthPort &&
           word(msg.data+12) != diagControl;
}

// Standard Get Card Status TLV. Never log application identifiers or PIN data.
bool cardStatus(const uint8_t *p, uint32_t n, uint32_t &present, uint32_t &ready, uint32_t *states = nullptr) {
    if (!p || n < 9 || p[8] > 5) return false;
    uint32_t at = 9;
    present = ready = 0;
    for (unsigned slot = 0; slot < p[8]; ++slot) {
        if (n-at < 6) return false;
        const bool inserted = p[at] == 1;
        if (inserted) present |= 1u << slot;
        unsigned apps = p[at+5];
        if (apps > 20) return false;
        at += 6;
        for (unsigned i = 0; i < apps; ++i) {
            if (n-at < 14 || p[at+6] > 32 || n-at < 14u+p[at+6]) return false;
            if (states && inserted && p[at] == 2 && p[at+1] < 32) *states |= 1u << p[at+1];
            if (inserted && p[at] == 2 && p[at+1] == 7) ready |= 1u << slot;
            at += 14u+p[at+6];
        }
    }
    return at == n;
}

// UIM physical slots may differ from the logical card indices. Skip
// each ICCID in place and retain only the state masks.
bool physicalSlots(const uint8_t *v, uint32_t bytes, uint32_t &present,
                   uint32_t &active, uint32_t &unknown) {
    if (!v || !bytes || v[0] > 5) return false;
    present = active = unknown = 0;
    unsigned at = 1;
    for (unsigned i = 0; i < v[0]; ++i) {
        if (bytes-at < 10 || v[at+9] > bytes-at-10) return false;
        const unsigned card = word(v+at), slot = word(v+at+4);
        if (card > 2 || slot > 1) return false;
        if (card == 2) present |= 1u << i;
        if (!card) unknown |= 1u << i;
        if (slot) active |= 1u << i;
        at += 10 + v[at+9];
    }
    return at == bytes;
}

// Variable-length operator labels and PLMNs are not retained.
bool networkCount(const uint8_t *v, uint32_t bytes, unsigned &count) {
    if (!v || bytes < 2) return false;
    count = v[0] | unsigned(v[1]) << 8;
    unsigned at = 2;
    for (unsigned i = 0; i < count; ++i) {
        if (bytes-at < 6 || v[at+5] > bytes-at-6) return false;
        at += 6 + v[at+5];
    }
    return at == bytes;
}

// QcomSdx70Baseband CommCenterUimRecovery.inc, UIM 0x38. Only the
// single unbound primary USIM on physical slot 1 is eligible. No PIN,
// persistent preference or slot switch. The AID stays in the packet.
void activatePrimary(Link &l,const uint8_t *v,unsigned bytes) {
    auto &card = l.queries[cardQuery];
    auto &q = l.queries[provisionQuery];
    if (l.stopping || !l.storage || l.rejected || card.attempts < 2 ||
        q.waiting || q.done || q.queued || q.attempts || !q.port ||
        q.port != card.port || q.node != card.node || q.node != l.router.remote_node ||
        bytes < 29 || (word(v)&0xffff) != 0xffff || (word(v+4)&0xffff) != 0xffff ||
        !v[8] || v[9] != 1) return;
    const uint8_t *aid = nullptr;
    unsigned length = 0, at = 15;
    for (unsigned i = 0; i < v[14]; ++i) {
        if (bytes-at < 14 || v[at+6] > 32 || bytes-at < 14u+v[at+6]) return;
        if (v[at] == 2) {
            if (aid || v[at+1] != 1 || !v[at+6]) return;
            aid = v+at+7;
            length = v[at+6];
        }
        at += 14+v[at+6];
    }
    if (!aid) return;
    if (!++l.transaction) ++l.transaction;
    uint8_t msg[49] = {0,uint8_t(l.transaction),uint8_t(l.transaction>>8),0x38,0,
                       uint8_t(10+length),0,1,2,0,0,1,0x10,uint8_t(2+length),0,1,uint8_t(length)};
    memcpy(msg+17,aid,length);
    if (!qcom_qrtr_send_data(&l.router,requests[provisionQuery].client,q.node,q.port,msg,17+length)) {
        q.txn = l.transaction;
        q.queued = true;
    }
}

bool statusReply(Link &l, const uint8_t *p) {
    if (word(p+24) != l.router.local_node) return false;
    QcomQmiMessage m = {};
    if (qcom_qmi_parse(p+32, word(p+20), &m) || m.length + QCOM_QMI_HEADER != word(p+20)) return false;
    if (word(p+28) == ssctlClient) {
        auto &stop = l.shutdown;
        auto &q = stop.request;
        if (!l.stopping || !q.attempts || word(p+8) != q.node || word(p+12) != q.port ||
            m.message != 0x21) return false;
        if (m.type == QCOM_QMI_INDICATION) { stop.ready = true; return true; }
        if (m.type == QCOM_QMI_RESPONSE && q.waiting && m.transaction == q.txn) {
            uint32_t bytes = 0;
            const auto *result = qcom_qmi_tlv(&m, 2, &bytes);
            if (!result || bytes != 4) return false;
            stop.accepted = word(result) == 0;
            q.waiting = false;
            q.done = true;
            return true;
        }
        return false;
    }
    for (unsigned i = 0; i < requestCount; ++i) {
        const Request &r = requests[i];
        Query &q = l.queries[i];
        if (!q.port || word(p+8) != q.node || word(p+12) != q.port || word(p+28) != r.client) continue;
        uint32_t bytes = 0;
        // The independent WDS status client can describe another bearer.
        // Only a notification to the mux-bound client affects our session.
        if (i == bindQuery && m.type == QCOM_QMI_INDICATION && m.message == 0x22) {
            const auto *v = qcom_qmi_tlv(&m, 0x01, &bytes);
            if (!v || bytes != 2) return false;
            uint32_t reasonBytes = 0;
            const auto *rsv = qcom_qmi_tlv(&m, 0x10, &reasonBytes);
            const unsigned reason = (rsv && reasonBytes == 2) ? (unsigned(rsv[0]) | (unsigned(rsv[1]) << 8)) : 0u;
            mpssLog("K80 MPSS WDS ind status=%u reconf=%u reason=%u\n", unsigned(v[0]), unsigned(v[1]), reason);
            // Invalidate even in-flight settings. On resume/reconfiguration
            // require a fresh snapshot before allowing packets to flow again.
            if (l.wdsStarted && (v[0] != 2 || v[1] || l.wdsSuspended)) {
                l.wdsSuspended = v[0] == 3;
                if (!l.wdsSuspended && v[0] != 2) {
                    l.wdsStarted = false;
                    if (l.owner == DataOwner::CommCenter && l.ccWdsReconnects < 6u) {
                        ++l.ccWdsReconnects;
                        auto &sq = l.queries[startQuery];
                        const uint32_t snode = sq.node, sport = sq.port;
                        sq = {};
                        sq.node = snode;
                        sq.port = sport;
                        sq.refresh = true;
                        clock_interval_to_deadline(2000, kMillisecondScale, &sq.deadline);
                        mpssLog("K80 MPSS WDS reconnect scheduled #%u reason=%u\n", l.ccWdsReconnects, reason);
                    }
                }
                l.network = {};
                l.queries[settingsQuery] = {};
            }
            return true;
        }
        if (i == powerQuery && q.attempts && m.type == QCOM_QMI_INDICATION && m.message == 0x25) {
            ++l.powerIndications;
            return true;
        }
        if (r.service==36 && m.type==QCOM_QMI_INDICATION && m.message==r.message && q.attempts) {
            const auto *token=qcom_qmi_tlv(&m,0x10,&bytes);
            if (!token || bytes!=4 || word(token)!=q.txn) return false;
            const auto *result=qcom_qmi_tlv(&m,1,&bytes);
            if (!result || bytes!=2) return false;
            auto present=[&](uint8_t key) {
                const auto *id=qcom_qmi_tlv(&m,key,&bytes);
                return unsigned(id && bytes>1 && bytes==unsigned(*id)+1);
            };
            const bool active = !result[0] && !result[1] && present(0x11) && !present(0x12);
            if (!q.accepted && active) {
                q.accepted=true;
                if (l.queries[platformQuery].accepted && l.queries[softwareQuery].accepted) {
                    auto &caps=l.queries[capabilitiesQuery];
                    if (caps.done) {
                        caps.done=false;
                        caps.refresh=true;
                        clock_interval_to_deadline(1000,kMillisecondScale,&caps.deadline);
                    }
                }
            }
            mpssLog("K80 MPSS PDC type=%u result=%u active=%u pending=%u\n",
                    i-platformQuery,unsigned(result[0])+(result[1]<<8),present(0x11),present(0x12));
            return true;
        }
        if (r.service == 66 && m.type == QCOM_QMI_INDICATION && m.message == 0x22) {
            const auto *state = qcom_qmi_tlv(&m,1,&bytes);
            if (!state || bytes != 4) return false;
            const auto *path = qcom_qmi_tlv(&m,2,&bytes);
            const char *paths[] = {domains[i-rootQuery].domain};
            if (!routeClass(path,bytes,paths)) return false;
            const auto *id = qcom_qmi_tlv(&m,3,&bytes);
            if (!id || bytes != 2) return false;
            if (!++l.transaction) ++l.transaction;
            uint8_t ack[48];
            const unsigned n = domainMessage(ack,i,l.transaction,id);
            const int rc = qcom_qrtr_send_data(&l.router,r.client,q.node,q.port,ack,n);
            mpssLog("K80 MPSS domain=%u state=%x ack=%d\n",i-rootQuery,word(state),rc);
            return true;
        }
        if (m.type == QCOM_QMI_RESPONSE) {
            const unsigned expected = i == powerQuery && q.legacyEvent ? 0x23 : r.message;
            if (m.message != expected) continue;
            if (!q.waiting || m.transaction != q.txn) return false;
            const auto *result = qcom_qmi_tlv(&m, 2, &bytes);
            if (!result || bytes != 4) return false;
            if (i == powerQuery) {
                const unsigned outcome = word(result) & 0xffff;
                mpssLog("K80 MPSS sysmon adsp event=%x result=%u error=%u\n",
                        expected,outcome,word(result)>>16);
                q.waiting = false;
                if (outcome == 1 && !q.legacyEvent) q.legacyEvent = true;
                else q.done = true;
                return true;
            }
            if (word(result) & 0xffff) {
                mpssLog("K80 MPSS QMI service=%u msg=%x error=%u\n", r.service, r.message, word(result) >> 16);
                q.waiting = false;
                if (i == onlineQuery) {
                    // The transition may still complete after a NOT_READY response.
                    auto &mode = l.queries[modeQuery];
                    mode = {};
                    mode.node = q.node;
                    mode.port = q.port;
                    mode.refresh = true;
                    clock_interval_to_deadline(5000,kMillisecondScale,&mode.deadline);
                    const unsigned error=word(result)>>16;
                    q.tryLow = error==52 && !q.lowAccepted &&
                               (q.attempts==1 || (!l.leftBootMode && q.tryLow && q.attempts<3));
                    q.done = !q.tryLow;
                    return true;
                }
                if (i == startQuery && q.attempts < 3) {
                    q.refresh = true;
                    q.done = false;
                    clock_interval_to_deadline(3000, kMillisecondScale, &q.deadline);
                    return true;
                }
                if (i == servingQuery) q.home=false;
                q.refresh = i == servingQuery && (word(result) >> 16) == 74 && q.attempts < 3;
                if (l.owner == DataOwner::CommCenter && (i == modeQuery || i == servingQuery) &&
                    (l.ccConfigured || l.queries[modeQuery].online)) q.refresh = true;
                q.done = !q.refresh;
                if (q.refresh) clock_interval_to_deadline(2000,kMillisecondScale,&q.deadline);
                return true;
            }
            if (r.service==36) { q.waiting=false; q.done=true; return true; }
            if (i == settingsQuery) {
                NetworkSettings net = {};
                auto u32 = [&](uint8_t id, uint32_t &out) {
                    const auto *field = qcom_qmi_tlv(&m,id,&bytes);
                    if (!field) return true;
                    if (bytes != 4) return false;
                    out = word(field);
                    return true;
                };
                if (!u32(0x1e,net.address) || !u32(0x20,net.gateway) ||
                    !u32(0x21,net.mask) || !u32(0x15,net.dns) || !u32(0x29,net.mtu)) return false;
                if (!net.dns && !u32(0x16,net.dns)) return false; // Secondary IPv4 DNS
                if (const auto *ip = qcom_qmi_tlv(&m,0x25,&bytes)) {
                    if (bytes != 17 || ip[16] > 128) return false;
                    memcpy(net.ipv6,ip,16);
                    net.prefix = ip[16];
                    net.has6 = true;
                }
                if (const auto *dns = qcom_qmi_tlv(&m,0x27,&bytes)) {
                    if (bytes != 16) return false;
                    memcpy(net.dns6,dns,16);
                }
                l.network = net;
                q.waiting = false;
                q.done = true;
                mpssLog("K80 MPSS WDS settings v4=%u v6=%u dns4=%u gw=%u mtu=%u\n",
                        unsigned(!!net.address),unsigned(net.has6),unsigned(!!net.dns),unsigned(!!net.gateway),net.mtu);
                return true;
            }
            if (i == dpmQuery) {
                q.waiting = false; q.done = q.accepted = true;
                mpssLog("K80 MPSS DPM open accepted=1\n");
                return true;
            }
            if (i == wdaQuery) {
                q.waiting = false;
                q.done = true;
                auto format = [&](uint8_t id) -> uint32_t {
                    const auto *v = qcom_qmi_tlv(&m,id,&bytes);
                    return v && bytes==4 ? word(v) : 0;
                };
                const auto raw=format(0x11), ul=format(0x12), dl=format(0x13);
                if (raw!=2 || ul!=9 || dl!=9) {
                    mpssLog("K80 MPSS WDA mismatch raw=%u ul=%u dl=%u\n",raw,ul,dl);
                    return true;
                }
                q.accepted = true;
                if (l.owner == DataOwner::CommCenter) {
                    l.dataSetup = true;
#ifdef ZORN_QCOM_BASEBAND
                    zorn_baseband_data_ready();
#endif
                }
                mpssLog("K80 MPSS WDA format accepted=1\n");
                return true;
            }
            if (i == bindQuery) {
                q.waiting = false; q.done = true;
                if (l.owner == DataOwner::CommCenter) l.ccWdsBound = true;
                else l.dataSetup = true;
                mpssLog("K80 MPSS WDS mux bound=%u\n", unsigned(wdsMux(l)));
                return true;
            }
            if (i == ipaInitQuery) {
                q.waiting = false;
                q.done = true;
                l.ipaAccepted = !word(result);
                mpssLog("K80 MPSS ipa INIT_DRIVER accepted=%u\n",unsigned(l.ipaAccepted));
                return true;
            }
            if (i == provisionQuery) {
                q.waiting = false;
                q.done = true;
                mpssLog("K80 MPSS UIM primary activation accepted\n");
                return true;
            }
            if (i == bandQuery) {
                auto count=[&](uint8_t key) {
                    const auto *v=qcom_qmi_tlv(&m,key,&bytes);
                    if (!v || bytes<2) return ~0u;
                    const unsigned n=v[0]+(unsigned(v[1])<<8);
                    return bytes==2+2*n ? n : ~0u;
                };
                auto maskPresent=[&](uint8_t key) {
                    const auto *v=qcom_qmi_tlv(&m,key,&bytes);
                    return v && bytes==8 ? unsigned((word(v)|word(v+4))!=0) : ~0u;
                };
                mpssLog("K80 MPSS DMS bands legacy=%u lteMask=%u lteCount=%u nrCount=%u\n",
                        maskPresent(1),maskPresent(0x10),count(0x12),count(0x13));
                q.waiting=false;
                q.done=true;
                return true;
            }
            if (i == systemQuery) {
                auto status=[&](uint8_t key) {
                    const auto *v=qcom_qmi_tlv(&m,key,&bytes);
                    return v && bytes==3 ? unsigned(v[0]) : ~0u;
                };
                mpssLog("K80 MPSS NAS status gsm=%u wcdma=%u lte=%u nr=%u\n",
                        status(0x12),status(0x13),status(0x14),status(0x4a));
                q.waiting=false;
                q.done=true;
                return true;
            }
            if (i == capabilitiesQuery) {
                const auto *v=qcom_qmi_tlv(&m,1,&bytes);
                if (!v || bytes<11 || bytes!=11u+v[10]) return false;
                if (v[10] && !q.accepted && l.repliesFromRam && l.queries[modeQuery].offline &&
                    l.queries[onlineQuery].done && !l.queries[onlineQuery].accepted) {
                    for (unsigned j=0;j<requestCount;++j)
                        if ((j==onlineQuery || j==modeQuery || j==bandQuery || j==servingQuery) &&
                            l.queries[j].done) l.queries[j]={};
                }
                q.accepted=v[10]!=0;
                unsigned radios=0;
                for (unsigned j=11;j<bytes;++j) if (v[j]<32) radios |= 1u<<v[j];
                mpssLog("K80 MPSS DMS data=%u sim=%u count=%u radios=%x\n",unsigned(v[8]),unsigned(v[9]),unsigned(v[10]),radios);
                q.waiting=false;
                q.done=true;
                return true;
            }
            if (i == selectionQuery) {
                const auto *rat=qcom_qmi_tlv(&m,0x11,&bytes);
                const unsigned mask=rat && bytes==2 ? unsigned(rat[0])+(unsigned(rat[1])<<8) : 0;
                const auto *domain=qcom_qmi_tlv(&m,0x18,&bytes);
                mpssLog("K80 MPSS NAS rat=%x domain=%u\n",mask,domain && bytes==4 ? word(domain) : ~0u);
                q.waiting=false;
                q.done=true;
                return true;
            }
            if (i == eventQuery || i == dmsBindQuery || i == nasBindQuery) {
                q.waiting = false;
                q.done = q.accepted = true;
                mpssLog("K80 MPSS policy service=%u msg=%x accepted=1\n",r.service,r.message);
                return true;
            }
            if (i == registerQuery) {
                q.waiting = false;
                q.done = true;
                mpssLog("K80 MPSS NAS automatic registration requested\n");
                return true;
            }
            if (i == onlineQuery) {
                q.waiting = false;
                auto &mode=l.queries[modeQuery];
                mode = {};
                if (q.tryLow) {
                    q.tryLow=false;
                    q.lowAccepted=true;
                    mode.node=q.node;
                    mode.port=q.port;
                    mode.refresh=true;
                    clock_interval_to_deadline(2000,kMillisecondScale,&mode.deadline);
                    mpssLog("K80 MPSS DMS low power accepted\n");
                } else {
                    q.done=true;
                    mpssLog("K80 MPSS DMS online accepted\n");
                }
                return true;
            }
            if (i == uimEvents) {
                const auto *mask = qcom_qmi_tlv(&m,0x10,&bytes);
                if (mask && bytes != 4) return false;
                mpssLog("K80 MPSS UIM events=%x\n", mask ? word(mask) : 0xffffffffu);
                q.done = true;
                q.waiting = false;
                return true;
            }
            if (r.service == 66) {
                const auto *state = qcom_qmi_tlv(&m,0x10,&bytes);
                if (state && bytes != 4) return false;
                mpssLog("K80 MPSS domain=%u subscribed=1 state=%x\n",
                        i-rootQuery,state ? word(state) : 0xffffffffu);
                q.done = true;
                q.waiting = false;
                return true;
            }
        } else if (i == eventQuery && m.type == QCOM_QMI_INDICATION && m.message == 1) {
            const auto *v = qcom_qmi_tlv(&m,0x14,&bytes);
            if (!v || bytes != 1 || !q.attempts) return false;
            auto &mode = l.queries[modeQuery];
            if (!mode.waiting && !mode.queued) mode.done = mode.refresh = false;
            mpssLog("K80 MPSS DMS mode indication=%u\n",unsigned(*v));
            return true;
        } else if (i == uimEvents) {
            if (!q.attempts || m.type != QCOM_QMI_INDICATION ||
                (m.message != 0x32 && m.message != 0x48)) return false;
        } else if (m.type != QCOM_QMI_INDICATION ||
                   i == powerQuery || i == ipaInitQuery || i == provisionQuery || r.service == 2 || r.service == 66 || i == signalQuery || i == scanQuery || m.message != (i == slotQuery ? 0x48 : r.service == 11 ? 0x32 : r.message)) return false;
        const auto *v = qcom_qmi_tlv(&m, r.service == 11 || i == scanQuery ? 0x10 : 1, &bytes);
        bool settling = false;
        if (i == modeQuery) {
            if (!v || bytes != 1) return false;
            uint32_t reason = 0, restricted = 0, fields = 0;
            if (const auto *p = qcom_qmi_tlv(&m,0x10,&bytes)) {
                if (bytes != 2) return false;
                fields |= 1;
                reason = p[0] | unsigned(p[1]) << 8;
            }
            if (const auto *p = qcom_qmi_tlv(&m,0x11,&bytes)) {
                if (bytes != 1) return false;
                fields |= 2;
                restricted = *p;
            }
            if (*v!=5) l.leftBootMode=true;
            q.bootWait=*v==5 && !l.leftBootMode;
            q.offline = *v == 3;
            q.canEnable = (*v == 1 || *v == 3 || q.bootWait) && !reason && !restricted;
            q.online = *v == 0 && !restricted;
            if (l.owner == DataOwner::CommCenter && m.type == QCOM_QMI_RESPONSE) {
                q.accepted = *v <= 3 || *v == 6 || *v == 7;
                clock_interval_to_deadline(10000, kMillisecondScale, &q.freshUntil);
            }
            settling = !q.online && (l.queries[onlineQuery].done || !q.canEnable ||
                       (q.bootWait && l.queries[onlineQuery].lowAccepted));
            if (q.online) {
                auto &nas=l.queries[servingQuery];
                if (!nas.registered && !nas.waiting && !nas.queued) {
                    nas.attempts=0;
                    nas.done=nas.refresh=false;
                }
            } else if (l.owner == DataOwner::CommCenter && (l.wdsStarted || l.wdsSuspended || l.network.address)) {
                l.wdsStarted = l.wdsSuspended = false;
                l.ccWdsReconnects = 0;
                l.network = {};
                l.queries[startQuery] = {};
                l.queries[settingsQuery] = {};
            }
            mpssLog("K80 MPSS DMS mode=%u offline=%u reason=%u restricted=%u fields=%u\n",
                    unsigned(*v),unsigned(q.offline),reason,restricted,fields);
        } else if (i == signalQuery) {
            int lte, nr;
            if (!signalPower(m,lte,nr)) return false;
            settling = !lte && !nr;
            mpssLog("K80 MPSS NAS RSRP lte=%d nr=%d\n",lte,nr);
        } else if (i == scanQuery) {
            uint32_t length = 0;
            const auto *result = qcom_qmi_tlv(&m,0x13,&length);
            unsigned count = 0;
            if ((!v && !result) || (result && length != 4) ||
                (v && !networkCount(v,bytes,count))) return false;
            mpssLog("K80 MPSS NAS scan listed=%u networks=%u result=%x\n",
                    unsigned(v != nullptr),count,result ? word(result) : 0xffffffffu);
        } else if (!v) return false;
        else if (i == slotQuery || (i == uimEvents && m.message == 0x48)) {
            uint32_t present, active, unknown;
            if (!physicalSlots(v,bytes,present,active,unknown)) return false;
            settling = unknown || !v[0];
            mpssLog("K80 MPSS slots present=%x active=%x unknown=%x\n",present,active,unknown);
        } else if (r.service == 11) {
            uint32_t present = 0, ready = 0, states = 0;
            if (!cardStatus(v, bytes, present, ready,&states)) return false;
            if (present == 1 && !ready && i == cardQuery && m.type == QCOM_QMI_RESPONSE)
                activatePrimary(l,v,bytes);
            else if (l.queries[provisionQuery].queued)
                l.queries[provisionQuery].queued = false;
            l.queries[cardQuery].inserted = present != 0;
            l.queries[cardQuery].usimReady = (present & ready) != 0;
            settling = !present || (present & ~ready);
            mpssLog("K80 MPSS UIM present=%x usimReady=%x states=%x gw=%x\n", present, ready,states,word(v)&0xffff);
        } else if (r.service == 3) {
            if (bytes < 5 || bytes != 5u + v[4]) { q.home=false; return false; }
            q.servingKnown = v[0] <= 4;
            q.registered = v[0] == 1;
            q.online = v[2] == 1;
            const auto roam=roamingIndicator(m);
            q.home = roam == Roaming::Home;
            if (l.owner == DataOwner::CommCenter && m.type == QCOM_QMI_RESPONSE)
                clock_interval_to_deadline(10000, kMillisecondScale, &q.freshUntil);
            // A partial Serving System indication can omit the roaming TLV
            // right after attachment. Revoke data eligibility until a fresh
            // snapshot confirms home service. Do not cancel an in-flight GET.
            if (l.storage && q.registered && q.online && roam==Roaming::Unknown &&
                m.type==QCOM_QMI_INDICATION && !q.waiting && !q.queued) {
                q.done=q.refresh=false;
            }
            // Initial serving system may report idle or searching before attach.
            settling = v[0] == 0 || v[0] == 2 || (v[0] == 1 && v[2] != 1);
            uint32_t radios = 0;
            for (unsigned j = 0; j < v[4]; ++j)
                if (v[5+j] < 32) radios |= 1u << v[5+j];
            mpssLog("K80 MPSS NAS registration=%u cs=%u ps=%u radios=%x roamIndicator=%u\n",
                  unsigned(v[0]), unsigned(v[1]), unsigned(v[2]), radios, unsigned(roam));
        } else {
            if (i == startQuery) {
                if (m.type != QCOM_QMI_RESPONSE || !v || bytes != 4 || !word(v)) return false;
                q.waiting = false;
                l.wdsSuspended = false;
                q.done = l.wdsStarted = true;
                mpssLog("K80 MPSS WDS network started=1\n");
                return true;
            }
            if (bytes != (m.type == QCOM_QMI_RESPONSE ? 1u : 2u)) return false;
            mpssLog("K80 MPSS WDS packetStatus=%u\n", unsigned(v[0]));
        }
        if (m.type == QCOM_QMI_RESPONSE) {
            q.waiting = false;
            // Allow time for registration after USIM initialization. An indication
            // cannot complete an outstanding request or reset this budget.
            q.refresh = settling && q.attempts < ((i == servingQuery || i == cardQuery) && l.storage ? 12u : 3u);
            // Keep the home-network decision fresh throughout a data session.
            if (i == servingQuery && l.storage && q.registered && q.online && q.home)
                q.refresh=true;
            if (l.owner == DataOwner::CommCenter && (i == modeQuery || i == servingQuery) &&
                (l.ccConfigured || l.queries[modeQuery].online)) q.refresh = true;
            q.done = !q.refresh;
            if (q.refresh)
                clock_interval_to_deadline(5000, kMillisecondScale, &q.deadline);
        } else if (!settling) {
            Query &snapshot = i == uimEvents
                ? l.queries[m.message == 0x48 ? slotQuery : cardQuery] : q;
            if (i == servingQuery && l.storage && q.registered && q.online && q.home) {
                if (!q.waiting && !q.queued) {
                    q.done=false;
                    q.refresh=true;
                    clock_interval_to_deadline(5000,kMillisecondScale,&q.deadline);
                }
            } else if (snapshot.refresh && !snapshot.waiting && !snapshot.queued) {
                snapshot.refresh = false;
                snapshot.done = true;
            }
        }
        return true;
    }
    return false;
}

void receive(void *ctx, QcomGlinkChannel *, const uint8_t *p, uint32_t n) {
    auto &l = *static_cast<Link *>(ctx);
    if (n < QCOM_QRTR_HEADER || word(p) != 1 || word(p+20) > n-QCOM_QRTR_HEADER) {
        ++l.unsupported;
        return;
    }
    const uint32_t type = word(p+4);
    if ((type == QCOM_QRTR_DATA || type == QCOM_QRTR_RESUME_TX) && word(p+24) != l.router.local_node) {
        int rc = -1;
        if (zorn_adsp_qrtr_bridge_pkt) rc = zorn_adsp_qrtr_bridge_pkt(p, n);
        static unsigned crossFailLogs;
        if (rc != 0 && crossFailLogs++ < 16)
            mpssLog("K80 QRTR mpss->other type=%u src=%u:%u dst=%u:%u len=%u rc=%d\n",
                    type, word(p+8), word(p+12), word(p+24), word(p+28), word(p+20), rc);
        return;
    }
    if (type == QCOM_QRTR_NEW_SERVER || type == QCOM_QRTR_DEL_SERVER) {
        if (word(p+20) < 20 || word(p+32) != type) return;
        const uint32_t service = word(p+36);
        const uint32_t srvNode = word(p+44), srvPort = word(p+48);
        if ((service || word(p+40) || srvNode || srvPort) && srvNode != l.router.local_node &&
            zorn_adsp_qrtr_bridge_server) {
            (void)zorn_adsp_qrtr_bridge_server(type, service, word(p+40), srvNode, srvPort);
        }
#ifdef ZORN_QCOM_BASEBAND
        // DPM configures the shared IPA hardware; keep it local. WDA is forwarded so
        // CommCenter can open WDA clients while cbd_board_request_allowed guards WDA_SET_DATA_FORMAT.
        if (l.owner == DataOwner::CommCenter && word(p+36) != requests[dpmQuery].service) {
            if (type == QCOM_QRTR_NEW_SERVER) {
                coachz_baseband_new_server(word(p+36), word(p+40), word(p+44), word(p+48));
                ++l.ccServersForwarded;
            } else {
                coachz_baseband_del_server(word(p+36), word(p+44), word(p+48));
            }
        }
#endif
        // Filter before the shared 32-entry table fills with unrelated services.
        if (type == QCOM_QRTR_NEW_SERVER) {
            ++l.announcements;
            if (service < 128) l.announced[service/32] |= 1u << (service%32);
        }
        if (type == QCOM_QRTR_NEW_SERVER && (service == 2 || service == 3 || service == 47 || service == 26 ||
                                             service == 5 || service == 9 || service == 0x12 || service == 0x21))
            mpssLog("K80 MPSS data service=%u instance=%x port=%u\n",service,word(p+40),word(p+48));
        if (service == 66) {
            if (type == QCOM_QRTR_NEW_SERVER) mpssLog("K80 MPSS servreg instance=%x\n",word(p+40));
            if (word(p+40) != 0xb401) return;
        } else if (service == ssctlService) {
            if (word(p+40) != ssctlInstance) return;
        } else if (service == ipaService) {
            if (word(p+40) != ipaInstance) return;
        } else if (service != 1 && service != 2 && service != 3 && service != 11 &&
                   service != 26 && service != 36 && service != 47) return;
    }
    if (type == QCOM_QRTR_DATA && imsDcmWdsPort(word(p+28))) {
        imsDcmWdsReceive(l, word(p+28), word(p+8), word(p+12), p + 32, word(p+20));
        if (word(p+16) != 0) {
            uint8_t ack[52];
            memset(ack, 0, sizeof ack);
            const uint32_t v = 1u, t = QCOM_QRTR_RESUME_TX, sz = 20u;
            memcpy(ack + 0, &v, 4);
            memcpy(ack + 4, &t, 4);
            memcpy(ack + 8, p + 24, 8);
            memcpy(ack + 20, &sz, 4);
            memcpy(ack + 24, p + 8, 8);
            memcpy(ack + 32, &t, 4);
            memcpy(ack + 36, p + 24, 8);
            (void)queuePacket(&l, ack, sizeof ack);
        }
        return;
    }
#ifdef ZORN_QCOM_BASEBAND
    if (l.owner == DataOwner::CommCenter && type == QCOM_QRTR_DATA && ccPort(word(p+28))) {
        coachz_baseband_qrtr(word(p+28), word(p+8), word(p+12), p + 32, word(p+20));
        ++l.ccRxDelivered;
        if (word(p+16) != 0) {
            uint8_t ack[52];
            memset(ack, 0, sizeof ack);
            const uint32_t v = 1u, t = QCOM_QRTR_RESUME_TX, sz = 20u;
            memcpy(ack + 0, &v, 4);
            memcpy(ack + 4, &t, 4);
            memcpy(ack + 8, p + 24, 8);
            memcpy(ack + 20, &sz, 4);
            memcpy(ack + 24, p + 8, 8);
            memcpy(ack + 32, &t, 4);
            memcpy(ack + 36, p + 24, 8);
            (void)queuePacket(&l, ack, sizeof ack);
            static unsigned ccResumes;
            if (ccResumes++ < 16)
                mpssLog("K80 MPSS cc resume_tx #%u port=0x%x peer=%u:%u\n",
                        ccResumes, word(p+28), word(p+8), word(p+12));
        }
        return;
    }
#endif
    const bool transfer = l.storage && l.files.ram && type==QCOM_QRTR_DATA &&
                          ZornMpss::Tftp::port(word(p+28));
    const bool file = transfer || (l.storage && type == QCOM_QRTR_DATA &&
                      (word(p+28) == filePort || word(p+28) == healthPort ||
                       word(p+28) == diagControl || word(p+28) == diagData));
    auto &router = file ? l.fileRouter : l.router;
    const auto resumes = router.resumes_sent;
    const auto unrouted = router.rx_unrouted;
    if (qcom_qrtr_receive(&router, p, n)) return;
    // Fix the flow key before a TFTP ACK can append another data window.
    // The shared codec queues RESUME_TX last using the sender as the flow
    // key. K80 af_qrtr.c qrtr_send_resume_tx keys it by the receiving
    // endpoint and reverses the DATA endpoints in the reply header.
    if (type == QCOM_QRTR_DATA && resumes != router.resumes_sent && l.pending) {
        auto &ack = l.queue[(l.first+l.pending-1)%kDepth];
        if (ack.bytes >= 44 && word(ack.data+4) == QCOM_QRTR_RESUME_TX) {
            memcpy(ack.data+8,p+24,8);
            memcpy(ack.data+24,p+8,8);
            memcpy(ack.data+36,p+24,8);
        }
    }
    if (transfer && router.hello_received && word(p+8)==router.remote_node && !l.stopping) {
        const unsigned peer=word(p+12);
        const auto before=l.files.finished;
        const auto &entry=l.files.transfers[ZornMpss::Tftp::slot(word(p+28))];
        if (entry.local==word(p+28) && !entry.ram && entry.peer==peer && !entry.sent && word(p+20)>=4 && l.files.blocks<20)
            mpssLog("K80 MPSS tftp first op=%u seq=%u bytes=%u\n",
                    unsigned(p[33]),(unsigned(p[34])<<8)|p[35],word(p+20));
        const bool bulk=entry.local==word(p+28) && entry.peer==peer &&
                        !entry.ram && entry.length>entry.block;
        const unsigned prior=entry.sent;
        const bool sent=l.files.handle(word(p+28),peer,p+32,word(p+20),[&](unsigned src,const uint8_t *body,unsigned bytes) {
            return queueDatagram(l,router,peer,src,body,bytes);
        });
        if (bulk && (!prior || !sent || l.files.finished!=before || word(p+16)))
            mpssLog("K80 MPSS tftp bulk prior=%u next=%u ok=%u end=%u flow=%u\n",
                    prior,entry.sent,unsigned(sent),unsigned(l.files.finished!=before),word(p+16));
        if (l.files.finished!=before && before<16)
            mpssLog("K80 MPSS tftp complete=%u\n",l.files.finished);
    }
    if (l.storage && (type == QCOM_QRTR_HELLO || type == QCOM_QRTR_BYE)) {
        l.fileRouter.hello_sent = 1; // one HELLO per physical link
        qcom_qrtr_receive(&l.fileRouter,p,n);
    }
    if (type == QCOM_QRTR_DEL_CLIENT && word(p+20) >= 12 && word(p+32) == type &&
        word(p+8) == l.router.remote_node && word(p+36) == l.router.remote_node) {
        const auto port = word(p+40);
        if (l.diag.peer == port) l.diag.peer=0;
        if (l.healthPeer == port) l.healthPeer = 0;
        if (l.ipaSubscriber == port) l.ipaSubscriber = 0;
        // linux-msm/rmtfs keeps handles across QRTR DEL_CLIENT.
        if (l.storage) ++l.portDrops;
    }
    if (type == QCOM_QRTR_HELLO && l.storage && l.storage->node != l.router.remote_node) {
        resetStorage(l);
        l.storage->node = l.router.remote_node;
        mpssLog("K80 MPSS RMTFS bound node=%u\n",l.storage->node);
    }
    if (type == QCOM_QRTR_HELLO && zorn_adsp_qrtr_replay_to_mpss)
        zorn_adsp_qrtr_replay_to_mpss();
    if (type == QCOM_QRTR_BYE) {
        resetStorage(l);
        imsDcmReset();
        for (auto &q : l.queries) q = {};
        l.first = l.pending = 0;
        l.router.hello_sent = 0;
        l.shutdown = {};
    }
    if (type == QCOM_QRTR_DEL_SERVER) {
        imsDcmPeerLost(word(p+36), word(p+44), word(p+48));
        auto &stop = l.shutdown.request;
        if (stop.node == word(p+44) && stop.port == word(p+48) && stop.queued) {
            stop.queued = false;
            stop.done = true;
        }
        for (unsigned i=dpmQuery; i<=bindQuery; ++i) {
            const auto &q = l.queries[i];
            if (q.node != word(p+44) || q.port != word(p+48)) continue;
            for (unsigned j=i; j<=settingsQuery; ++j) l.queries[j] = {};
            l.wdsStarted = l.wdsSuspended = l.dataSetup = l.ccWdsBound = false;
            l.ccWdsReconnects = 0;
            l.network = {};
            break;
        }
        for (auto &q : l.queries)
            if (q.node == word(p+44) && q.port == word(p+48)) q = {};
    }
    // The shared router only dispatches server ports. Its unrouted
    // counter includes every client response and indication.
    if (type == QCOM_QRTR_DATA && !file && router.rx_unrouted != unrouted) {
        if (statusReply(l,p)) ++l.clientHandled;
        else if (++l.clientOther <= 4) {
            unsigned service = 0;
            for (const auto &r : requests)
                if (word(p+28) == r.client) service = r.service;
            if (word(p+28) == ssctlClient) service = ssctlService;
            QcomQmiMessage m = {};
            const bool valid = service && word(p+8) == router.remote_node &&
                !qcom_qmi_parse(p+32,word(p+20),&m) &&
                m.length + QCOM_QMI_HEADER == word(p+20);
            mpssLog("K80 MPSS other service=%u type=%x msg=%x\n",service,
                    valid ? unsigned(m.type) : 0xffu,valid ? unsigned(m.message) : 0xffffu);
        }
    }
    uint32_t mask = 0;
    // Keep the existing low-service mask ABI. Track IPA separately.
    for (unsigned i = 0; i < l.router.remote_count; ++i) {
        const auto &remote = l.router.remote[i];
        if (remote.service < 32) mask |= 1u << remote.service;
    }
    const int index = qcom_qrtr_find_remote(&l.router, ipaService);
    const uint32_t ipaNode = index < 0 ? 0 : l.router.remote[index].node;
    const uint32_t ipaPort = index < 0 ? 0 : l.router.remote[index].port;
    if (l.ipaNode != ipaNode || l.ipaPort != ipaPort) {
        l.ipaAccepted = l.ipaReady = l.wdsStarted = l.wdsSuspended = l.dataSetup = l.ccWdsBound = false;
        l.ccWdsReconnects = 0;
        l.network = {};
        for (unsigned j = dpmQuery; j <= settingsQuery; ++j) l.queries[j] = {};
        l.ipaNode = ipaNode;
        l.ipaPort = ipaPort;
        mpssLog("K80 MPSS ipa node=%u port=%u\n", ipaNode, ipaPort);
    }
    if (mask != l.services) {
        l.services = mask;
        mpssLog("K80 MPSS QRTR services=%x node=%u\n", mask, l.router.remote_node);
    }
}
}
