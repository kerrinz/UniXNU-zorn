// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornMpssQmi.inc"

#ifdef ZORN_MPSS_PASSIVE_OPEN
extern "C" int zorn_mpss_glink_poll(QcomGlink *, unsigned *);
#endif

namespace ModemRouter {
void kick(void *) { ring(kMpssClient, QCOM_IPCC_SIGNAL_GLINK_QMP); }

#ifdef ZORN_QCOM_BASEBAND
void ccPut32(uint8_t *p, uint32_t v) {
    p[0] = uint8_t(v); p[1] = uint8_t(v >> 8);
    p[2] = uint8_t(v >> 16); p[3] = uint8_t(v >> 24);
}

void ccSend(uint32_t local_port, uint32_t node, uint32_t port, const void *body, uint32_t len) {
    if (!link || link->stopping || !link->router.hello_received || !body || !len) return;
    if (!ccPort(local_port) || len > sizeof(link->queue[0].data) - QCOM_QRTR_HEADER) return;
    const int index = qcom_qrtr_find_remote(&link->router, requests[startQuery].service);
    if (index >= 0 && link->router.remote[index].node == node && link->router.remote[index].port == port) {
        QcomQmiMessage m{};
        if (qcom_qmi_parse(static_cast<const uint8_t *>(body), len, &m) ||
            m.length + QCOM_QMI_HEADER != len ||
            (m.message == requests[startQuery].message && !ccDataAllowed(*link, mach_absolute_time()))) return;
    }
    const uint32_t padded = (len + 3u) & ~3u;
    const uint32_t total = QCOM_QRTR_HEADER + padded;
    static uint8_t pkt[sizeof(link->queue[0].data)];
    ccPut32(pkt + 0, 1u);
    ccPut32(pkt + 4, QCOM_QRTR_DATA);
    ccPut32(pkt + 8, link->router.local_node);
    ccPut32(pkt + 12, local_port);
    ccPut32(pkt + 16, 0u);
    ccPut32(pkt + 20, len);
    ccPut32(pkt + 24, node);
    ccPut32(pkt + 28, port);
    memcpy(pkt + QCOM_QRTR_HEADER, body, len);
    if (padded > len) memset(pkt + QCOM_QRTR_HEADER + len, 0, padded - len);
    if (!queuePacket(link, pkt, total)) ++link->ccTxSent;
    else mpssLog("K80 MPSS cc tx queue full pending=%u\n", link->pending);
}

void ccDelClient(uint32_t local_port) {
    if (!link || link->stopping || !link->router.hello_received) return;
    uint8_t pkt[52];
    memset(pkt, 0, sizeof pkt);
    ccPut32(pkt + 0, 1u);
    ccPut32(pkt + 4, QCOM_QRTR_DEL_CLIENT);
    ccPut32(pkt + 8, link->router.local_node);
    ccPut32(pkt + 12, QCOM_QRTR_PORT_CTRL);
    ccPut32(pkt + 20, 20u);
    ccPut32(pkt + 24, link->router.remote_node);
    ccPut32(pkt + 28, QCOM_QRTR_PORT_CTRL);
    ccPut32(pkt + 32, QCOM_QRTR_DEL_CLIENT);
    ccPut32(pkt + 36, link->router.local_node);
    ccPut32(pkt + 40, local_port);
    (void)queuePacket(link, pkt, sizeof pkt);
}

#endif

volatile uint8_t *lookup(uint16_t id, uint32_t &bytes) {
    HoujiSmemReader r = {sparseWord, &gSmemW, (uint32_t)kSmemSize, 0, 8192, 0, 0};
    HoujiSmemPart part = {};
    uint32_t at = 0;
    if (houji_smem_partition_ro(&r, 0, kMpssPid, &part) ||
        houji_smem_item_ro(&r, &part, id, &at, &bytes) || (at & 3)) return nullptr;
    return gSmemW.va + at;
}

int start() {
    uint32_t size = 0;
    auto *d = reinterpret_cast<volatile uint32_t *>(lookup(kItemGlinkDesc, size));
    if (!d || size < 32) return -2;
    auto *tx = lookup(kItemGlinkTx, size);
    if (!tx || size < kGlinkFifo || (size & 7)) return -22;
    auto *l = static_cast<Link *>(IOMalloc(sizeof(Link)));
    if (!l) return -12;
    bzero(l, sizeof(Link));
    int system = 0;
    bool bridge = false;
#ifdef ZORN_QCOM_BASEBAND
    bridge = coachz_baseband_enabled() != 0;
#endif
    l->owner = dataOwner(PE_parse_boot_argn("zmsys", &system, sizeof system) && system == 1, bridge);
    mpssLog("K80 MPSS data owner=%s\n", l->owner == DataOwner::System ? "en1" :
            l->owner == DataOwner::CommCenter ? "CommCenter" : "scoped");
    if (gStorageOwner == DsmOwner::Modem) l->storage = &ModemStorage::fs;
    qcom_glink_init(&l->glink, {d+1,d,tx,size}, {d+3,d+2,nullptr,0}, kick, nullptr);
    static const QcomGlinkClient callbacks = {state, receive};
    l->channel = qcom_glink_channel(&l->glink, "IPCRTR", kIntent, kCount,
                                    l->intents, &callbacks, l, 0);
    if (!l->channel) {
        IOFree(l, sizeof(Link));
        return -22;
    }
    if (l->storage && l->storage->shadowSource) {
        l->files.ram=static_cast<uint8_t *>(IOMalloc(ZornMpss::Tftp::limit));
        if (l->files.ram) bzero(l->files.ram,ZornMpss::Tftp::limit);
        l->files.firmware=zorn_mcfg_read;
    }
    link = l;
    return 0;
}

void service() {
    if (!link || link->glink.broken || (gModemSlave & kFatal)) return;
    Link &l = *link;
    if (!l.glink.rx.data) {
        uint32_t size = 0;
        auto *rx = lookup(kItemGlinkRx, size);
        if (rx && size >= 32 && !(size & 7)) qcom_glink_set_rx(&l.glink, rx, size);
    }
#ifdef ZORN_MPSS_PASSIVE_OPEN
    unsigned acks = 0;
    const int polled = zorn_mpss_glink_poll(&l.glink, &acks);
    if (acks) mpssLog("K80 MPSS GLINK passive ack=%u\n", acks);
#else
    const int polled = qcom_glink_poll(&l.glink);
#endif
    if (polled < 0) {
        mpssLog("K80 MPSS GLINK stopped\n");
        return;
    }
    l.adspUp = (gSlave & (kReady | kFatal)) == kReady && !gGlink.broken;
    if (l.channel->up) issueQueries(l);
    if (l.channel->up) checkHealth(l);
    if (l.channel->up) imsDcmPoll(l);
#ifdef ZORN_QCOM_BASEBAND
    const bool live = l.channel->up && ccReady(l, mach_absolute_time());
    static bool prevLive = false;
    if (!l.ccConfigured) prevLive = false;
    if (l.ccConfigured && live != prevLive) {
        prevLive = live;
        zorn_baseband_bootstage(live ? 3 : 0);
    }
    if (live && (l.ccConfigured || l.queries[modeQuery].online)) {
        if (!l.ccConfigured) {
            l.ccConfigured = true;
            prevLive = true;
            coachz_baseband_configure(ccSend, ccDelClient);
            zorn_baseband_bootstage(3);
            mpssLog("K80 MPSS CommCenter bridge configured servers=%u\n", l.ccServersForwarded);
            l.ccStartSec = 0;
            clock_interval_to_deadline(10000, kMillisecondScale, &l.ccNextReport);
        }
        coachz_baseband_poll();
        if (mach_absolute_time() >= l.ccNextReport) {
            l.ccStartSec += 10;
            clock_interval_to_deadline(10000, kMillisecondScale, &l.ccNextReport);
            coachz_baseband_report(l.ccStartSec);
            mpssLog("K80 MPSS cc qrtr tx=%u rx=%u srv=%u\n", l.ccTxSent, l.ccRxDelivered, l.ccServersForwarded);
        }
    }
#endif
    while (l.pending && l.channel->up) {
        Packet &msg = l.queue[l.first];
        Query *q = queuedQuery(l, msg);
        const bool health = healthCheck(msg);
        const bool indication = ipaIndication(msg);
        const bool stale = stalePacket(msg, q) ||
            (indication && (!l.ipaAccepted || l.stopping || word(msg.data+28) != l.ipaSubscriber)) || (health && (l.stopping || !l.healthQueued ||
            l.healthPeer != word(msg.data+28) || l.fileRouter.remote_node != word(msg.data+24)));
        int rc = stale ? 0 : qcom_glink_send(&l.glink, l.channel, msg.data, msg.bytes);
        if (rc == QcomGlinkAgain) break;
        if (indication) {
            l.ipaIndQueued = false;
            l.ipaReady = !stale && !rc;
            mpssLog("K80 MPSS ipa INIT_COMPLETE sent=%u\n",unsigned(l.ipaReady));
        }
        if (health) {
            l.healthQueued = false;
            if (!stale && !rc) l.healthSent = true;
        }
        if (q) {
            q->queued = false;
            if (rc && q == &l.queries[servingQuery]) q->home=false;
            q->waiting = !rc;
            q->done = rc != 0;
            ++q->attempts;
            const bool scan = q == &l.queries[scanQuery];
            const bool init = q == &l.queries[ipaInitQuery];
            if (init && !rc) l.ipaInitSent = true;
            if (scan && !rc) l.scanSent = true;
            clock_interval_to_deadline(init ? 60000 : scan ? 20000 : q == &l.queries[powerQuery] ? 5000 : 3000, kMillisecondScale, &q->deadline);
        }
        if (rc) mpssLog("K80 MPSS IPCRTR send=%d\n", rc);
        l.first = (l.first + 1) % kDepth;
        --l.pending;
    }
}
}
