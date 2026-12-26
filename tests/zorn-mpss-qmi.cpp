// SPDX-License-Identifier: BSD-2-Clause-Patent
// Link with the Houji battery/QcomQrtr.c implementation.
#include "../drivers/ZornAudio/QcomQrtr.h"
#include "../drivers/ZornAudio/QcomGlink.h"
#include "../drivers/ZornAudio/ZornMpssIpa.h"
#include "../drivers/ZornAudio/ZornMpssRmtfs.h"
#include "../drivers/ZornAudio/ZornMpssTftp.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <cstring>
static uint64_t now;
static constexpr unsigned kMillisecondScale = 1;
static uint64_t mach_absolute_time() { return now; }
static void clock_interval_to_deadline(unsigned ms, unsigned, uint64_t *until) { *until = now + ms; }
static unsigned cardsSeen, slotsSeen;
static void zorn_adsp_notify_modem_up() {}
static void zorn_adsp_qrtr_replay_to_mpss() {}
static int zorn_adsp_qrtr_bridge_server(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) { return 0; }
static int zorn_adsp_qrtr_bridge_pkt(const uint8_t *, uint32_t) { return 0; }
static void mpssLog(const char *format, ...) {
    if (strstr(format,"UIM present=")) ++cardsSeen;
    if (strstr(format,"slots present=")) ++slotsSeen;
}
#include "../drivers/ZornAudio/ZornMpssQmi.inc"
using namespace ModemRouter;

static_assert(dataOwner(false,false)==DataOwner::Scoped);
static_assert(dataOwner(false,true)==DataOwner::CommCenter);
static_assert(dataOwner(true,false)==DataOwner::System);
static_assert(dataOwner(true,true)==DataOwner::System);
static_assert(ccPort(0x4100) && ccPort(0x417f) && !ccPort(0x4180));

static void sendQuery(Link &l, Query &q) {
    // This helper targets one legacy query at a time. Keep newly added
    // optional policy queries quiescent unless a test explicitly targets them.
    for (auto i : {dmsBindQuery,nasBindQuery,capabilitiesQuery}) {
        const int server=qcom_qrtr_find_remote(&l.router,requests[i].service);
        if (server<0 || &q==&l.queries[i]) continue;
        l.queries[i].node=l.router.remote[server].node;
        l.queries[i].port=l.router.remote[server].port;
        l.queries[i].done=l.queries[i].accepted=true;
    }
    if (&q != &l.queries[eventQuery]) {
        if (const int i=qcom_qrtr_find_remote(&l.router,requests[eventQuery].service); i>=0) {
            l.queries[eventQuery].node=l.router.remote[i].node;
            l.queries[eventQuery].port=l.router.remote[i].port;
        }
        l.queries[eventQuery].done = true;
    }
    if (&q != &l.queries[selectionQuery]) {
        if (const int i=qcom_qrtr_find_remote(&l.router,requests[selectionQuery].service); i>=0) {
            l.queries[selectionQuery].node=l.router.remote[i].node;
            l.queries[selectionQuery].port=l.router.remote[i].port;
        }
        l.queries[selectionQuery].done = true;
    }
    issueQueries(l);
    assert(l.pending == 1 && queuedQuery(l,l.queue[l.first]) == &q);
    l.pending = 0;
    q.queued = false;
    q.waiting = true;
    ++q.attempts;
    q.deadline = now + 3000;
}

static void reply(Link &l, unsigned index, const uint8_t *value, unsigned size,
                  bool indication = false, uint8_t message = 0, uint8_t error = 0) {
    const auto &r = requests[index];
    Query &q = l.queries[index];
    uint32_t packet[32] = {1, QCOM_QRTR_DATA, q.node, q.port, 0,
                           17 + size, 1, r.client};
    auto *p = reinterpret_cast<uint8_t *>(packet);
    p[32] = indication ? QCOM_QMI_INDICATION : QCOM_QMI_RESPONSE;
    p[33] = uint8_t(q.txn);
    p[34] = uint8_t(q.txn >> 8);
    p[35] = message ? message : indication && index == 0 ? 0x32 : r.message;
    p[37] = 10 + size;
    p[39] = 2;
    p[40] = 4;
    p[42] = error!=0; p[44]=error;
    p[46] = r.service == 11 || r.service == 66 || index == scanQuery ? 0x10 : 1;
    if (index == settingsQuery) p[46] = 0x1e;
    if (index == signalQuery) p[46] = 0x14;
    p[47] = size;
    memcpy(p+49,value,size);
    receive(&l,nullptr,p,49+size);
}

static void testLocator(Link &l) {
    state(&l,nullptr,1);
    assert(l.pending == 1 && word(l.queue[0].data+4) == QCOM_QRTR_HELLO);
    l.pending = 0;
    uint32_t hello[] = {1,QCOM_QRTR_HELLO,2,QCOM_QRTR_PORT_CTRL,0,4,1,
                        QCOM_QRTR_PORT_CTRL,QCOM_QRTR_HELLO};
    receive(&l,nullptr,reinterpret_cast<uint8_t *>(hello),sizeof hello);
    const auto *ad = l.queue[0].data;
    assert(l.pending == 1 && word(ad+4) == QCOM_QRTR_NEW_SERVER &&
           word(ad+36) == QCOM_SERVLOC_SERVICE && word(ad+40) == QCOM_SERVLOC_INSTANCE &&
           word(ad+48) == locatorPort);
    auto query = [&](const char *name, unsigned expected, uint32_t instance) {
        l.pending = 0;
        uint32_t packet[32] = {1,QCOM_QRTR_DATA,2,90,0,0,1,locatorPort};
        const unsigned n = strlen(name);
        packet[5] = 10+n;
        auto *raw = reinterpret_cast<uint8_t *>(packet);
        raw[33] = 42;
        raw[35] = QCOM_SERVLOC_GET_DOMAIN_LIST;
        raw[37] = 3+n;
        raw[39] = 1;
        raw[40] = n;
        memcpy(raw+42,name,n);
        packet[6] = 7;
        receive(&l,nullptr,raw,42+n);
        assert(!l.pending);
        packet[6] = 1;
        receive(&l,nullptr,raw,42+n);
        const auto &reply = l.queue[0];
        assert(l.pending == 1 && !stalePacket(reply,queuedQuery(l,reply)));
        const auto *p = reply.data;
        assert(word(p+12) == locatorPort && word(p+24) == 2 && word(p+28) == 90);
        QcomQmiMessage m = {};
        assert(!qcom_qmi_parse(p+32,word(p+20),&m));
        assert(m.type == QCOM_QMI_RESPONSE && m.transaction == 42);
        uint32_t bytes = 0;
        const auto *total = qcom_qmi_tlv(&m,0x10,&bytes);
        assert(total && bytes == 2 && total[0] == expected);
        const auto *list = qcom_qmi_tlv(&m,0x12,&bytes);
        if (expected) {
            assert(list && list[0] == expected && bytes >= 11u+list[1]);
            assert(word(list+2+list[1]) == instance);
        } else assert(!list);
    };
    query("tms/servreg",6,180);
    query("gps/gps_service",1,180);
    query("oempd/srv1",1,180);
    query("avs/audio",1,74);
    query("unknown/service",0,0);
    assert(l.locatorKinds == 31 && l.locatorMisses == 1);
    memcpy(l.glink.last_unknown,"DS",3);
    assert(channelClass(l.glink) == 1);
    uint32_t server[] = {1,QCOM_QRTR_NEW_SERVER,2,QCOM_QRTR_PORT_CTRL,0,20,
                         1,QCOM_QRTR_PORT_CTRL,QCOM_QRTR_NEW_SERVER,49,0x101,2,123};
    auto announce = [&] { receive(&l,nullptr,reinterpret_cast<uint8_t *>(server),sizeof server); };
    announce();
    assert(!l.ipaPort);
    server[10] = 0x201;
    announce();
    assert(l.ipaPort == 123 && l.ipaNode == 2 && !l.services);
    server[1] = server[8] = QCOM_QRTR_DEL_SERVER;
    announce();
    assert(!l.ipaPort && !l.ipaNode);
    hello[1] = hello[8] = QCOM_QRTR_BYE;
    receive(&l,nullptr,reinterpret_cast<uint8_t *>(hello),sizeof hello);
    assert(!l.pending && !l.router.hello_received);
}

static void testShutdown() {
    static Link l;
    state(&l,nullptr,1);
    l.router.hello_received = 1;
    l.router.remote_node = 2;
    l.pending = 0;
    uint32_t server[] = {1,QCOM_QRTR_NEW_SERVER,2,QCOM_QRTR_PORT_CTRL,0,20,
                         1,QCOM_QRTR_PORT_CTRL,QCOM_QRTR_NEW_SERVER,43,0x1102,2,80};
    auto announce = [&] { receive(&l,nullptr,reinterpret_cast<uint8_t *>(server),sizeof server); };
    announce();
    assert(!requestShutdown(l));
    server[10] = 0x1202;
    announce();
    assert(requestShutdown(l) && !requestShutdown(l) && l.pending == 1);
    auto &s = l.shutdown;
    auto &q = s.request;
    assert(queuedQuery(l,l.queue[0]) == &q && l.queue[0].data[35] == 0x21);
    q.queued = false;
    q.waiting = true;
    ++q.attempts;
    uint32_t packet[12] = {1,QCOM_QRTR_DATA,2,81,0,14,1,ssctlClient};
    auto *raw = reinterpret_cast<uint8_t *>(packet);
    raw[32] = QCOM_QMI_RESPONSE;
    raw[33] = q.txn;
    raw[35] = 0x21;
    raw[37] = 7;
    raw[39] = 2;
    raw[40] = 4;
    receive(&l,nullptr,raw,sizeof packet);
    assert(!s.accepted && !q.done);
    packet[3] = 80;
    raw[33]++;
    receive(&l,nullptr,raw,sizeof packet);
    assert(!s.accepted && !q.done);
    raw[33]--;
    receive(&l,nullptr,raw,sizeof packet);
    assert(s.accepted && q.done && !s.ready);
    raw[32] = QCOM_QMI_INDICATION;
    raw[37] = 0;
    packet[5] = 7;
    receive(&l,nullptr,raw,40);
    assert(s.ready);
}

static void testStorage() {
    static Link l;
    ZornMpss::Rmtfs fs = {};
    uint8_t source[512] = {};
    fs.files[0] = {source,sizeof source,0,0};
    fs.physical = 0x10000000;
    fs.publish = [](void *, uint32_t, const uint8_t *, uint32_t) { return false; };
    l.storage = &fs;
    state(&l,nullptr,1);
    l.pending = 0;
    uint32_t hello[] = {1,QCOM_QRTR_HELLO,2,QCOM_QRTR_PORT_CTRL,0,4,1,
                        QCOM_QRTR_PORT_CTRL,QCOM_QRTR_HELLO};
    receive(&l,nullptr,reinterpret_cast<uint8_t *>(hello),sizeof hello);
    const auto *ad = l.queue[1].data;
    assert(l.pending == 7 && fs.node == 2 && word(ad+4) == QCOM_QRTR_NEW_SERVER &&
           word(ad+36) == 14 && word(ad+40) == 1 && word(ad+48) == storagePort);
    l.pending = 0;
    assert(word(l.queue[4].data+36) == imsDcmService && word(l.queue[4].data+48) == imsDcmHostPort);
    assert(word(l.queue[5].data+36) == 4096 && word(l.queue[5].data+48) == filePort);
    assert(word(l.queue[6].data+36) == 60 && word(l.queue[6].data+48) == healthPort);
    uint32_t agent[16] = {1,QCOM_QRTR_DATA,2,94,0,25,1,healthPort};
    auto *body = reinterpret_cast<uint8_t *>(agent)+32;
    const uint8_t registration[] = {0,1,0,0x20,0,18,0,0x10,8,0,'m','s','m','_','m','p','s','s',
                                     0x11,4,0,0,0,0,0};
    memcpy(body,registration,sizeof registration);
    auto health = [&] {
        l.pending = 0;
        receive(&l,nullptr,body-32,sizeof agent);
        assert(l.pending == 1 && !stalePacket(l.queue[0],nullptr));
        return l.queue[0].data[44];
    };
    body[10] = 'x';
    assert(health() == 41 && !l.healthPeer);
    body[10] = 'm';
    assert(health() == 0 && l.healthPeer == 94);
    checkHealth(l);
    assert(!l.healthQueued);
    l.pending = 0;
    checkHealth(l);
    assert(l.pending == 1 && l.healthQueued && healthCheck(l.queue[0]));
    assert(!stalePacket(l.queue[0],nullptr) && word(l.queue[0].data+28) == 94);
    l.healthQueued = false;
    l.healthSent = true;
    const uint8_t complete[] = {0,2,0,0x22,0,7,0,0x10,4,0,0,0,0,0};
    memcpy(body,complete,sizeof complete);
    agent[5] = sizeof complete;
    agent[3] = 95;
    assert(health() == 41 && !l.healthDone);
    agent[3] = 94;
    assert(!health() && l.healthDone);
    l.pending = 0;
    checkHealth(l);
    assert(!l.pending);
    uint32_t file[] = {1,QCOM_QRTR_DATA,2,93,0,4,1,filePort,0x00780200};
    receive(&l,nullptr,reinterpret_cast<uint8_t *>(file),sizeof file);
    assert(l.fileWrites == 1 && l.pending == 1 && !stalePacket(l.queue[0],nullptr));
    assert(l.queue[0].data[33] == 5 && l.queue[0].data[35] == 2);
    l.pending = 0;
    const auto *heap = l.queue[2].data;
    assert(word(heap+36) == 0x34 && word(heap+40) == 0x101 && word(heap+48) == heapPort);
    const auto *ipa = l.queue[3].data;
    assert(word(ipa+36) == 49 && word(ipa+40) == 0x101 && word(ipa+48) == ipaHostPort);
    uint32_t frame[11] = {1,QCOM_QRTR_DATA,2,92,0,11,1,ipaHostPort};
    auto *msg = reinterpret_cast<uint8_t *>(frame);
    const uint8_t reg[] = {0,14,0,0x20,0,4,0,0x10,1,0,1};
    memcpy(msg+32,reg,sizeof reg);
    receive(&l,nullptr,msg,sizeof frame);
    assert(l.pending == 1 && l.ipaSubscriber == 92 && l.ipaRegistrations == 1);
    assert(!stalePacket(l.queue[0],nullptr) && word(l.queue[0].data+20) == 14);
    msg[35] = 0x35;
    receive(&l,nullptr,msg,sizeof frame);
    assert(l.pending == 1 && !l.ipaNotifications);
    l.ipaInitSent = true;
    msg[39] = 1;
    receive(&l,nullptr,msg,sizeof frame);
    assert(l.pending == 2 && l.ipaNotifications == 1 && l.ipaUcReady);
    l.ipaComplete = [](uint8_t *p,unsigned,uint16_t) -> unsigned {
        const uint8_t wire[] = {4,1,0,0x22,0,7,0,2,4,0,0,0,0,0};
        memcpy(p,wire,sizeof wire);
        return sizeof wire;
    };
    completeIpa(l);
    assert(l.pending == 2);
    l.ipaAccepted = true;
    completeIpa(l);
    completeIpa(l);
    assert(l.pending == 3 && ipaIndication(l.queue[2]) && !stalePacket(l.queue[2],nullptr));
    l.ipaComplete = nullptr;
    auto query = [&](uint8_t op, uint8_t client, uint8_t error) {
        l.pending = 0;
        uint32_t frame[12] = {1,QCOM_QRTR_DATA,2,91,0,14,1,heapPort};
        auto *p = reinterpret_cast<uint8_t *>(frame);
        const uint8_t request[] = {0,13,0,op,0,7,0,1,4,0,client,0,0,0};
        memcpy(p+32,request,sizeof request);
        receive(&l,nullptr,p,sizeof frame);
        const auto &r = l.queue[0];
        assert(l.pending == 1 && !stalePacket(r,nullptr));
        assert(word(r.data+20) == (error ? 14 : 21) && r.data[44] == error);
        if (!error) assert(r.data[46] == 0x10 && !word(r.data+49));
    };
    query(0x24,0,0);
    query(0x24,6,2);
    query(0x24,9,41);
    query(0x22,0,94);
    assert(l.sizeQueries == 3 && l.heapDenied == 3);
    l.pending = 0;
    uint32_t packet[15] = {1,QCOM_QRTR_DATA,3,90,0,25,1,storagePort};
    auto *raw = reinterpret_cast<uint8_t *>(packet);
    const uint8_t open[] = {0,42,0,1,0,18,0,1,15,0};
    memcpy(raw+32,open,sizeof open);
    memcpy(raw+42,"/boot/modem_fs1",15);
    receive(&l,nullptr,raw,sizeof packet);
    assert(!l.pending && !fs.files[0].opened);
    packet[2] = 2;
    packet[4] = 1;
    receive(&l,nullptr,raw,sizeof packet);
    const auto *ack = l.queue[1].data;
    assert(l.router.resumes_sent == 1 && word(ack+4) == QCOM_QRTR_RESUME_TX);
    assert(word(ack+8) == 1 && word(ack+12) == storagePort);
    assert(word(ack+24) == 2 && word(ack+28) == 90);
    assert(word(ack+36) == 1 && word(ack+40) == storagePort);
    assert(l.pending == 2 && !l.rejected && l.replies == 1 && fs.files[0].opened);
    assert(!stalePacket(l.queue[0],nullptr));
    uint32_t del[] = {1,QCOM_QRTR_DEL_CLIENT,2,QCOM_QRTR_PORT_CTRL,0,12,1,
                      QCOM_QRTR_PORT_CTRL,QCOM_QRTR_DEL_CLIENT,2,90};
    receive(&l,nullptr,reinterpret_cast<uint8_t *>(del),sizeof del);
    assert(fs.files[0].opened && l.ipaSubscriber == 92 && l.portDrops);
    hello[1] = hello[8] = QCOM_QRTR_BYE;
    receive(&l,nullptr,reinterpret_cast<uint8_t *>(hello),sizeof hello);
    assert(!l.pending && !l.healthPeer && !l.ipaSubscriber && fs.node == QCOM_QRTR_NODE_BROADCAST && !fs.files[0].opened);
    packet[2] = packet[4] = 0;
    receive(&l,nullptr,raw,sizeof packet);
    assert(!l.pending && !fs.files[0].opened);
    hello[1] = hello[8] = QCOM_QRTR_HELLO;
    hello[2] = 0;
    receive(&l,nullptr,reinterpret_cast<uint8_t *>(hello),sizeof hello);
    assert(fs.node == 0 && l.router.hello_received);
    l.pending = 0;
    receive(&l,nullptr,raw,sizeof packet);
    assert(l.pending == 1 && l.replies == 2 && fs.files[0].opened);
    assert(word(l.queue[l.first].data+24) == 0);
    hello[1] = hello[8] = QCOM_QRTR_BYE;
    receive(&l,nullptr,reinterpret_cast<uint8_t *>(hello),sizeof hello);
    assert(!l.pending && fs.node == QCOM_QRTR_NODE_BROADCAST && !fs.files[0].opened);
}

static void testDomains() {
    static Link l;
    ZornMpss::Rmtfs fs = {};
    l.storage = &fs;
    qcom_qrtr_init(&l.router,1,queuePacket,&l);
    l.router.hello_received = 1;
    l.router.remote_node = 2;
    l.router.remote_count = 1;
    l.router.remote[0] = {66,0xb401,2,33};
    issueQueries(l);
    assert(!l.pending);
    l.locatorAnswers = 1;
    issueQueries(l);
    assert(l.pending == 2);
    for (unsigned i = 0; i < 2; ++i) {
        auto &q = l.queries[rootQuery+i];
        auto *raw = l.queue[i].data;
        const unsigned n = strlen(domains[i].domain);
        assert(queuedQuery(l,l.queue[i]) == &q && raw[35] == 0x20);
        assert(word(raw+20) == 14+n && raw[42] == 1 && !memcmp(raw+46,domains[i].domain,n));
        q.queued = false;
        q.waiting = true;
        const uint8_t up[] = {0xff,0xff,0xff,0x1f};
        reply(l,rootQuery+i,up,sizeof up);
        assert(q.done);
    }
    l.pending = 0;
    uint32_t frame[24] = {1,QCOM_QRTR_DATA,2,33,0,0,1,requests[rootQuery].client};
    const char *name = domains[0].domain;
    const unsigned n = strlen(name);
    auto *p = reinterpret_cast<uint8_t *>(frame)+32;
    const uint8_t header[] = {4,1,0,0x22,0,0,0,1,4,0,255,255,255,15,2,0,0};
    memcpy(p,header,sizeof header);
    p[5] = 15+n; p[15] = n;
    memcpy(p+17,name,n);
    const uint8_t transaction[] = {3,2,0,13,0};
    memcpy(p+17+n,transaction,sizeof transaction);
    frame[5] = 22+n;
    receive(&l,nullptr,p-32,sizeof frame);
    auto &ack = l.queue[0];
    assert(l.pending == 1 && !stalePacket(ack,nullptr) && ack.data[35] == 0x23);
    assert(word(ack.data+20) == 15+n && ack.data[45+n] == 13);
}

static void testPowerEvent() {
    static Link l;
    qcom_qrtr_init(&l.router,1,queuePacket,&l);
    l.router.hello_received = 1;
    l.router.remote_node = 2;
    l.router.remote_count = 1;
    l.router.remote[0] = {43,ssctlInstance,2,37};
    issueQueries(l);
    assert(!l.pending);
    l.adspUp = true;
    auto &q = l.queries[powerQuery];
    sendQuery(l,q);
    auto *p = l.queue[0].data;
    assert(word(p+20) == 36 && p[35] == 0x25 && !memcmp(p+43,"adsp",4));
    assert(p[47] == 2 && word(p+50) == 1 && p[54] == 3 && p[61] == 0x10);
    uint32_t frame[12] = {1,QCOM_QRTR_DATA,2,37,0,14,1,requests[powerQuery].client};
    auto *data = reinterpret_cast<uint8_t *>(frame);
    const uint8_t fail[] = {2,uint8_t(q.txn),0,0x25,0,7,0,2,4,0,1,0,94,0};
    memcpy(data+32,fail,sizeof fail);
    receive(&l,nullptr,data,sizeof frame);
    assert(q.legacyEvent && !q.done);
    data[32] = QCOM_QMI_INDICATION;
    receive(&l,nullptr,data,sizeof frame);
    assert(l.powerIndications == 1 && !q.done && q.legacyEvent);
    data[32] = QCOM_QMI_RESPONSE;
    sendQuery(l,q);
    assert(word(p+20) == 29 && p[35] == 0x23 && p[54] == 0x10);
    data[33] = q.txn;
    receive(&l,nullptr,data,sizeof frame);
    assert(q.waiting);
    data[35] = 0x23;
    data[42] = data[44] = 0;
    receive(&l,nullptr,data,sizeof frame);
    assert(q.done && !q.waiting);
    assert(l.clientHandled == 3 && l.clientOther == 1);
    frame[7] = 0x9999;
    receive(&l,nullptr,data,sizeof frame);
    assert(l.clientHandled == 3 && l.clientOther == 2);
    assert(l.router.rx_unrouted == l.clientHandled + l.clientOther);
}

static void testUnboundUsim() {
    static Link l;
    ZornMpss::Rmtfs storage = {};
    l.storage = &storage;
    qcom_qrtr_init(&l.router,1,queuePacket,&l);
    l.router.hello_received = 1;
    l.router.remote_count = 1;
    l.router.remote[0] = {11,1,0,25};
    l.router.remote_node = 0;
    auto &card = l.queries[cardQuery];
    auto &q = l.queries[provisionQuery];
    card.node = q.node = 0;
    card.port = q.port = 25;
    card.attempts = 2;
    uint8_t raw[32] = {255,255,255,255,255,255,255,255,1,1,0,0,0,0,1,2,1,0,0,0,0,3,7,8,9};
    activatePrimary(l,raw,31);
    raw[16] = 7;
    activatePrimary(l,raw,32);
    raw[16] = 1;
    raw[0] = 0;
    activatePrimary(l,raw,32);
    assert(!l.pending);
    raw[0] = 255;
    activatePrimary(l,raw,32);
    activatePrimary(l,raw,32);
    const auto *msg = l.queue[0].data+32;
    assert(l.pending == 1 && q.queued && msg[3] == 0x38 && msg[5] == 13);
    assert(msg[10] == 0 && msg[11] == 1 && msg[15] == 1 && msg[16] == 3);
    assert(!memcmp(msg+17,raw+22,3));
    q.queued = false;
    q.waiting = true;
    ++q.attempts;
    reply(l,provisionQuery,raw,0);
    assert(q.done && !q.waiting);
}

static void testDataSession() {
    static Link l;
    static ZornMpss::Rmtfs storage;
    l.storage = &storage;
    qcom_qrtr_init(&l.router,1,queuePacket,&l);
    l.router.hello_received = 1;
    l.router.remote_node = 2;
    l.router.remote_count = 5;
    unsigned j = 0;
    for (unsigned service : {11u,3u,1u,47u,26u}) {
        l.router.remote[j++] = {service,1,2,service+100};
        for (unsigned i=0; i<dpmQuery; ++i) if (requests[i].service == service) {
            auto &q = l.queries[i];
            q.node = 2;
            q.port = service+100;
            q.done = true;
        }
    }
    l.queries[cardQuery].usimReady = true;
    l.queries[eventQuery].done = true;
    l.queries[selectionQuery].node = 2; l.queries[selectionQuery].port = 103;
    l.queries[selectionQuery].done = true;
    l.queries[nasBindQuery].node=2;
    l.queries[nasBindQuery].port=103;
    l.queries[nasBindQuery].done=l.queries[nasBindQuery].accepted=true;
    auto &nas = l.queries[servingQuery];
    nas.registered = nas.online = true;
    issueQueries(l);
    assert(!l.pending);
    l.ipaAccepted = true;
    uint8_t handle[] = {1,0,0,0};
    for (auto i : {dpmQuery,wdaQuery,bindQuery,startQuery}) {
        if (i == startQuery) {
            issueQueries(l);
            assert(!l.pending && l.dataSetup);
            nas.home = true;
            issueQueries(l);
            assert(!l.pending);
            l.ipaReady = true;
        }
        sendQuery(l,l.queries[i]);
        auto *p = l.queue[l.first].data;
        QcomQmiMessage m = {};
        assert(!qcom_qmi_parse(p+32,word(p+20),&m));
        assert(m.length+7 == word(p+20) && m.message == requests[i].message);
        if (i == dpmQuery) assert(word(p+51)==2 && word(p+55)==24);
        if (i == startQuery) {
            assert(word(p+12)==requests[bindQuery].client && word(p+28)==101);
            uint32_t prefBytes = 0;
            const auto *pref = qcom_qmi_tlv(&m, 0x19, &prefBytes);
            assert(pref && prefBytes == 1 && pref[0] == 4);
        }
        if (i == wdaQuery) {
            uint32_t packet[] = {1,QCOM_QRTR_DATA,2,126,0,35,1,requests[i].client,0,0,0,0,0,0,0,0,0};
            auto *raw = reinterpret_cast<uint8_t *>(packet);
            memcpy(raw+32,p+32,7);
            raw[32]=2; raw[37]=28;
            raw[39]=2; raw[40]=4;
            memcpy(raw+46,p+39,21);
            receive(&l,nullptr,raw,sizeof packet);
        } else reply(l,i,handle,i == startQuery ? 4 : 0);
        assert(l.queries[i].done);
    }
    assert(l.wdsStarted);
    sendQuery(l,l.queries[settingsQuery]);
    const uint8_t ip[] = {1,0,0,10};
    reply(l,settingsQuery,ip,sizeof ip);
    assert(l.queries[settingsQuery].done && l.network.address == 0x0a000001);
    auto status=[&](uint8_t state,uint8_t reconfigure) {
        const uint8_t values[]={state,reconfigure};
        reply(l,bindQuery,values,sizeof values,true,0x22);
    };
    status(2,0);
    assert(l.wdsStarted && l.network.address && !l.wdsSuspended);
    status(3,0);
    issueQueries(l);
    assert(l.wdsStarted && l.wdsSuspended && !l.network.address && !l.pending);
    status(2,0);
    sendQuery(l,l.queries[settingsQuery]);
    status(2,1);
    assert(!l.wdsSuspended && !l.queries[settingsQuery].waiting);
    sendQuery(l,l.queries[settingsQuery]);
    reply(l,settingsQuery,ip,sizeof ip);
    assert(l.network.address==0x0a000001);
    status(1,0);
    assert(!l.wdsStarted && !l.network.address && !l.queries[settingsQuery].done);
    const uint8_t partial[] = {1,2,1,0,1,12};
    nas.refresh=true;
    nas.done=false;
    nas.deadline=now+5000;
    reply(l,servingQuery,partial,sizeof partial,true);
    assert(!nas.home && !nas.done && !nas.refresh);
    issueQueries(l);
    assert(nas.queued && !nas.home);
    nas.queued=false;
    nas.home=true;
    // A lost serving-system response must revoke the prior home decision.
    nas.done=false;
    nas.waiting=true;
    nas.deadline=now;
    nas.attempts=3;
    issueQueries(l);
    assert(!nas.home);
}

static void testConfigIndications() {
    static Link l;
    l.router.local_node=1;
    l.queries[capabilitiesQuery].done=true;
    for (unsigned i : {platformQuery,softwareQuery}) {
        auto &q=l.queries[i];
        q.node=2; q.port=45; q.txn=17; q.attempts=1; q.waiting=true;
        uint8_t zero=0;
        reply(l,i,&zero,0);
        assert(q.done && !q.accepted);
        uint32_t pkt[16]={1,QCOM_QRTR_DATA,2,45,0,24,1,requests[i].client};
        auto *raw=reinterpret_cast<uint8_t *>(pkt);
        uint8_t ind[]={4,0,0,0x22,0,17,0,1,2,0,0,0,0x10,4,0,16,0,0,0,0x11,2,0,1,42};
        memcpy(raw+32,ind,sizeof ind);
        assert(!statusReply(l,raw) && !q.accepted);
        raw[32+15]=17;
        assert(statusReply(l,raw) && q.accepted);
        assert(l.queries[capabilitiesQuery].refresh==(i==softwareQuery));
    }
}

static void testPrimaryClients() {
    static Link l;
    static ZornMpss::Rmtfs storage;
    l.storage=&storage;
    qcom_qrtr_init(&l.router,1,queuePacket,&l);
    l.router.hello_received=1;
    l.router.remote_node=2;
    l.router.remote_count=2;
    l.router.remote[0]={2,1,2,50};
    l.router.remote[1]={3,1,2,51};
    issueQueries(l);
    assert(l.pending==2);
    unsigned j=0;
    for (auto i : {dmsBindQuery,nasBindQuery}) {
        auto &q=l.queries[i];
        const auto *p=l.queue[j++].data;
        const bool dms=i==dmsBindQuery;
        assert(q.queued && word(p+12)==requests[dms?modeQuery:servingQuery].client);
        assert(word(p+20)==(dms?14:11) && p[35]==(dms?0x54:0x45));
        assert(p[39]==1 && p[40]==(dms?4:1) && p[42]==unsigned(dms));
        q.queued=false; q.waiting=true;
        reply(l,i,p,0);
        assert(q.done && q.accepted);
    }
    l.pending=0;
    issueQueries(l);
    assert(l.queries[modeQuery].queued && l.queries[servingQuery].queued);
    assert(!l.queries[onlineQuery].queued);
}

static void testIpaPolicy() {
    static Link l;
    static ZornMpss::Rmtfs fs;
    l.storage=&fs;
    qcom_qrtr_init(&l.router,1,queuePacket,&l);
    l.router.remote_node=2;
    l.router.hello_received=1;
    auto send=[&](uint8_t *p,unsigned n) {
        p[5]=uint8_t(n-7);
        p[6]=uint8_t((n-7)>>8);
        ipaRequest(&l,&l.router,ipaHostPort,2,92,p,n);
    };
    uint8_t config[7+56]={0,4,0,0x27};
    for (unsigned j=0;j<8;++j) {
        config[7+j*7]=j?0x14+j:0x10;
        config[8+j*7]=4;
        config[10+j*7]=3+j;
    }
    send(config,sizeof config);
    assert(!l.pending);
    l.ipaAccepted=true;
    send(config,sizeof config);
    assert(l.pending==1 && l.policy.peripheral==3 && l.policy.limits[6]==10);
    uint8_t request[11+173*64]={0,5,0,0x23,0,0,0,0x15};
    for (unsigned count : {9u,64u}) {
        const unsigned len=1+173*count;
        request[8]=uint8_t(len); request[9]=uint8_t(len>>8); request[10]=uint8_t(count);
        for (unsigned j=0;j<count;++j) {
            request[11+173*j+163]=0xaa;
            request[11+173*j+168]=uint8_t(j+5);
        }
        l.pending=0;
        send(request,9+len);
        assert(!l.pending);
        send(request,10+len);
        const auto *reply=l.queue[0].data+32;
        assert(l.pending==1 && l.policy.length==len+3 && reply[14]==0x11 && reply[17]==count);
        assert(reply[5]+256*reply[6]==11+4*count && reply[15]+256*reply[16]==1+4*count);
        for (unsigned j=0;j<count;++j) assert(word(reply+18+4*j)==j+5);
    }
    resetStorage(l);
    assert(!l.policy.length && !l.policy.pending[4+168]);
}

static void testDiagCounts() {
    static Link l;
    static ZornMpss::Rmtfs fs;
    static uint32_t shadow;
    l.storage=&fs;
    qcom_qrtr_init(&l.fileRouter,1,queuePacket,&l);
    l.fileRouter.remote_node=2;
    l.fileRouter.hello_received=1;
    uint8_t feature[]={8,0,0,0,8,0,0,0,4,0,0,0,0xff,0xff,0xff,0xff};
    auto request=[&](unsigned port,const uint8_t *data,unsigned len) {
        diagRequest(&l,&l.fileRouter,port,2,94,data,len);
    };
    request(diagControl,feature,sizeof feature);
    assert(!l.pending);
    fs.shadowSource=&shadow;
    request(diagControl,feature,sizeof feature-1);
    assert(!l.pending);
    request(diagControl,feature,sizeof feature);
    assert(l.pending==4 && word(l.queue[0].data+44)==0x8a043);
    const auto mask=l.queue[1].data+32;
    assert(word(mask)==11 && word(mask+15)==121 && word(mask+19+14*4)==0x18);
    assert(!word(mask+23));
    l.diag.peer=0;
    feature[4]=7;
    feature[8]=3;
    request(diagControl,feature,sizeof feature-1);
    assert(l.pending==8 && word(l.queue[4].data+44)==0x8a043);
    uint8_t domain[]={33,0,0,0,15,0,0,0,2,0,0,0,0,0,0,0,0,0,0,0,'m','p',0};
    request(diagControl,domain,sizeof domain);
    request(diagControl,domain,sizeof domain);
    assert(l.diag.domains==1 && l.pending==10 && word(l.queue[9].data+44)==2);
    domain[16]=9;
    request(diagControl,domain,sizeof domain);
    assert(l.pending==10);
    uint8_t frame[25]={0x7e,1,20,0,146};
    frame[18]=14; frame[20]=8; frame[24]=0x7e;
    request(diagData,frame,sizeof frame-1);
    request(diagData,frame,sizeof frame);
    assert(l.diag.frames==1 && l.diag.invalid==1 && l.diag.errors[1]==1);
}

static void testStartupWake() {
    static Link l;
    static ZornMpss::Rmtfs fs;
    l.storage=&fs;
    qcom_qrtr_init(&l.router,1,queuePacket,&l);
    l.router.remote_node=2;
    l.router.hello_received=1;
    l.router.remote_count=2;
    l.router.remote[0]={2,1,2,30};
    l.router.remote[1]={11,1,2,31};
    for (auto i : {cardQuery,slotQuery,uimEvents}) {
        auto &u=l.queries[i];
        u.node=2; u.port=31; u.done=true;
    }
    auto &card=l.queries[cardQuery];
    auto &mode=l.queries[modeQuery];
    auto &set=l.queries[onlineQuery];
    card.inserted=true;
    sendQuery(l,mode);
    uint8_t value=5;
    reply(l,modeQuery,&value,1);
    issueQueries(l);
    assert(mode.bootWait && !l.pending);
    card.usimReady=l.ipaReady=l.dataSetup=true;
    l.queries[capabilitiesQuery].accepted=false;
    issueQueries(l);
    assert(!l.pending);
    sendQuery(l,set);
    assert(l.queue[l.first].data[42]==1);
    reply(l,onlineQuery,&value,0,false,0,52);
    now+=5000;
    sendQuery(l,mode);
    reply(l,modeQuery,&value,1);
    sendQuery(l,set);
    assert(l.queue[l.first].data[42]==1);
    reply(l,onlineQuery,&value,0);
    now+=2000;
    sendQuery(l,mode);
    reply(l,modeQuery,&value,1);
    issueQueries(l);
    assert(!l.pending && mode.refresh);
    now+=5000;
    sendQuery(l,mode);
    value=1;
    reply(l,modeQuery,&value,1);
    sendQuery(l,set);
    assert(l.queue[l.first].data[42]==0);
    reply(l,onlineQuery,&value,0);
    sendQuery(l,mode);
    value=0;
    reply(l,modeQuery,&value,1);
    assert(mode.online && l.leftBootMode);
    mode={}; set={};
    sendQuery(l,mode);
    value=5;
    reply(l,modeQuery,&value,1);
    issueQueries(l);
    assert(!mode.bootWait && !mode.canEnable && !l.pending);
}

static void testFirmwareFlow() {
    static Link l;
    static ZornMpss::Rmtfs fs;
    static uint8_t ram[ZornMpss::Tftp::limit];
    l.storage=&fs;
    state(&l,nullptr,1);
    uint32_t hello[]={1,QCOM_QRTR_HELLO,0,QCOM_QRTR_PORT_CTRL,0,4,1,
                      QCOM_QRTR_PORT_CTRL,QCOM_QRTR_HELLO};
    receive(&l,nullptr,reinterpret_cast<uint8_t *>(hello),sizeof hello);
    l.files.ram=ram;
    l.files.firmware=[](const char *,uint32_t pos,uint8_t *out,uint32_t n,uint32_t *size) {
        if (size) *size=484076;
        assert(pos+n<=484076);
        for (unsigned j=0;j<n;++j) out[j]=uint8_t((pos+j)%251);
        return true;
    };
    const char req[]="\0\1/readonly/firmware/image/modem_pr/so/test.mbn\0octet\0blksize\0" "7680\0wsize\0" "10\0seek\0" "4096\0rsize\0" "183418";
    uint32_t pkt[48]={1,QCOM_QRTR_DATA,0,73,0,sizeof req,1,filePort};
    auto *raw=reinterpret_cast<uint8_t *>(pkt);
    memcpy(raw+32,req,sizeof req);
    l.pending=0;
    receive(&l,nullptr,raw,32+sizeof req);
    assert(l.pending==1);
    const unsigned port=word(l.queue[0].data+12);
    assert(ZornMpss::Tftp::port(port));
    pkt[7]=port;
    pkt[5]=4;
    unsigned total=0;
    for (unsigned seq=0;seq<=24;seq+=4) {
        pkt[4]=seq==16;
        pkt[8]=(seq<<24)|0x400;
        l.first=kDepth-1;
        l.pending=0;
        receive(&l,nullptr,raw,36);
        assert(l.pending==(seq==24 ? 0 : 4+pkt[4]));
        if (pkt[4]) {
            const auto *ack=l.queue[l.first].data;
            assert(word(ack+4)==QCOM_QRTR_RESUME_TX && word(ack+12)==port &&
                   word(ack+28)==73 && word(ack+36)==1 && word(ack+40)==port);
        }
        for (unsigned i=pkt[4];i<l.pending;++i) {
            const auto &msg=l.queue[(l.first+i)%kDepth];
            const auto *d=msg.data;
            assert(!stalePacket(msg,nullptr) && word(d+12)==port && word(d+28)==73);
            assert(d[33]==3 && d[35]==seq+1+i-pkt[4]);
            for (unsigned j=4;j<word(d+20);++j)
                assert(d[32+j]==uint8_t((4096+total++)%251));
        }
    }
    assert(total==183418 && l.files.finished==1 && l.files.fills==2);
}

static void testEmbeddedOwner() {
    static Link l;
    static ZornMpss::Rmtfs fs;
    l.storage = &fs;
    l.owner = DataOwner::CommCenter;
    qcom_qrtr_init(&l.router,1,queuePacket,&l);
    l.router.remote_node = 2;
    l.router.hello_received = 1;
    l.router.remote_count = 2;
    l.router.remote[0] = {2,1,2,30};
    l.router.remote[1] = {1,1,2,31};
    l.ipaReady = l.dataSetup = true;
    auto &mode = l.queries[modeQuery];
    assert(!ccReady(l,now));
    sendQuery(l,mode);
    uint8_t value = 0;
    reply(l,modeQuery,&value,1);
    assert(ccReady(l,now) && mode.online && mode.refresh && !ccDataAllowed(l,now));
    assert(!ccReady(l,now+10000));
    issueQueries(l);
    assert(!l.pending && !l.queries[bindQuery].queued);
    l.ccConfigured = true;
    auto &nas = l.queries[servingQuery];
    nas.node = 2; nas.port = 32;
    nas.online = nas.home = nas.registered = true;
    nas.freshUntil = now + 5000;
    l.queries[cardQuery].usimReady = true;
    assert(ccDataAllowed(l,now) && !ccDataAllowed(l,now+5000));
    nas.home = false;
    assert(!ccDataAllowed(l,now));
    nas.home = true;
    mode.online = false;
    assert(ccReady(l,now) && !ccDataAllowed(l,now));
    mode.node = 3;
    assert(!ccReady(l,now));
    mode.node = 2;
    l.stopping = true;
    assert(!ccReady(l,now));
}

static void testCommCenterHybridWds() {
    const uint64_t savedNow = now;
    static Link l;
    static ZornMpss::Rmtfs fs;
    l.storage = &fs;
    l.owner = DataOwner::CommCenter;
    qcom_qrtr_init(&l.router, 1, queuePacket, &l);
    l.router.remote_node = 2;
    l.router.hello_received = 1;
    l.router.remote_count = 5;
    l.router.remote[0] = {2, 1, 2, 30};
    l.router.remote[1] = {1, 1, 2, 31};
    l.router.remote[2] = {3, 1, 2, 32};
    l.router.remote[3] = {26, 1, 2, 33};
    l.router.remote[4] = {11, 1, 2, 34};
    l.ipaAccepted = l.ipaReady = l.dataSetup = l.ccConfigured = true;
    for (unsigned i = 0; i < requestCount; ++i) {
        auto &q = l.queries[i];
        q.node = 2;
        q.port = requests[i].service == 1 ? 31 : requests[i].service == 2 ? 30 : requests[i].service == 26 ? 33 : requests[i].service == 11 ? 34 : 32;
        q.done = true;
    }
    l.queries[bindQuery].done = false;
    l.queries[startQuery].done = false;
    l.queries[settingsQuery].done = false;
    l.queries[wdaQuery].accepted = true;
    l.queries[dmsBindQuery].accepted = true;
    l.queries[nasBindQuery].accepted = true;
    auto &mode = l.queries[modeQuery];
    mode.node = 2; mode.port = 30; mode.accepted = mode.online = true;
    mode.done = true; mode.freshUntil = now + 10000;
    l.queries[cardQuery].usimReady = true;
    auto &nas = l.queries[servingQuery];
    nas.node = 2; nas.port = 32; nas.online = nas.home = nas.registered = true;
    nas.done = true; nas.freshUntil = now + 10000;

    auto markSent = [&](Query &q) {
        assert(q.queued && l.pending == 1);
        l.pending = 0;
        q.queued = false;
        q.waiting = true;
        ++q.attempts;
        q.deadline = now + 3000;
    };

    // 1. bindQuery fires with mux=2 and sets ccWdsBound (standalone status client 2 stays skipped)
    l.queries[2].done = false;
    issueQueries(l);
    assert(!l.queries[2].queued);
    assert(l.queries[bindQuery].queued && l.pending == 1);
    const auto &bindPkt = l.queue[l.first];
    assert(word(bindPkt.data + 12) == requests[bindQuery].client && word(bindPkt.data + 28) == 31);
    QcomQmiMessage bm = {};
    assert(!qcom_qmi_parse(bindPkt.data + 32, word(bindPkt.data + 20), &bm));
    assert(bm.message == 0xa2);
    uint32_t mlen = 0;
    const auto *mv = qcom_qmi_tlv(&bm, 0x11, &mlen);
    assert(mv && mlen == 1 && mv[0] == 2);
    markSent(l.queries[bindQuery]);
    reply(l, bindQuery, nullptr, 0);
    assert(l.ccWdsBound && l.queries[bindQuery].done);

    // 2. startQuery fails once with transient error 14 (CALL_FAILED), retries and succeeds
    issueQueries(l);
    markSent(l.queries[startQuery]);
    reply(l, startQuery, nullptr, 0, false, 0, 14);
    assert(l.queries[startQuery].refresh && !l.queries[startQuery].done && !l.wdsStarted);
    now += 3000;
    issueQueries(l);
    markSent(l.queries[startQuery]);
    uint8_t handle[4] = {1, 2, 3, 4};
    reply(l, startQuery, handle, 4);
    assert(l.wdsStarted && l.queries[startQuery].done);

    // 3. settingsQuery populates l.network
    issueQueries(l);
    markSent(l.queries[settingsQuery]);
    uint8_t stlv[] = {
        0x02,4,0, 0,0,0,0,
        0x1e,4,0, 10,1,2,3,
        0x20,4,0, 10,1,2,1,
        0x21,4,0, 255,255,255,0,
        0x15,4,0, 8,8,8,8,
        0x29,4,0, 0x78,0x05,0,0
    };
    uint32_t spkt[40] = {1, QCOM_QRTR_DATA, 2, 31, 0, 7 + sizeof stlv, 1, requests[settingsQuery].client};
    auto *sp = reinterpret_cast<uint8_t *>(spkt);
    sp[32] = QCOM_QMI_RESPONSE;
    sp[33] = uint8_t(l.queries[settingsQuery].txn);
    sp[34] = uint8_t(l.queries[settingsQuery].txn >> 8);
    sp[35] = requests[settingsQuery].message;
    sp[37] = sizeof stlv;
    memcpy(sp + 39, stlv, sizeof stlv);
    receive(&l, nullptr, sp, 39 + sizeof stlv);
    assert(l.queries[settingsQuery].done && l.network.address && l.network.gateway && l.network.mtu == 1400);

    // 3b. WDS disconnect indication (status=1, reason=1) schedules reconnect after 2000ms
    uint8_t wdsInd[] = {
        0x01,2,0, 1,0,
        0x10,2,0, 1,0
    };
    uint32_t ipkt[40] = {1, QCOM_QRTR_DATA, 2, 31, 0, 7 + sizeof wdsInd, 1, requests[bindQuery].client};
    auto *ip = reinterpret_cast<uint8_t *>(ipkt);
    ip[32] = QCOM_QMI_INDICATION;
    ip[33] = 9; ip[34] = 0;
    ip[35] = 0x22; ip[36] = 0;
    ip[37] = sizeof wdsInd;
    memcpy(ip + 39, wdsInd, sizeof wdsInd);
    receive(&l, nullptr, ip, 39 + sizeof wdsInd);
    assert(!l.wdsStarted && !l.wdsSuspended && !l.network.address);
    assert(!l.queries[settingsQuery].done && l.ccWdsReconnects == 1);
    assert(l.queries[startQuery].refresh && !l.queries[startQuery].done);
    now += 1999;
    issueQueries(l);
    assert(!l.pending);
    now += 1;
    issueQueries(l);
    assert(l.queries[startQuery].queued && l.pending == 1);
    markSent(l.queries[startQuery]);
    uint8_t handle2[4] = {5, 6, 7, 8};
    reply(l, startQuery, handle2, 4);
    assert(l.wdsStarted && l.queries[startQuery].done);
    issueQueries(l);
    markSent(l.queries[settingsQuery]);
    sp[33] = uint8_t(l.queries[settingsQuery].txn);
    sp[34] = uint8_t(l.queries[settingsQuery].txn >> 8);
    receive(&l, nullptr, sp, 39 + sizeof stlv);
    assert(l.queries[settingsQuery].done && l.network.address && l.network.gateway && l.network.mtu == 1400);

    // 4. modeQuery offline (1) resets wdsStarted/network/startQuery/settingsQuery/ccWdsReconnects
    mode.done = false; mode.refresh = false;
    issueQueries(l);
    markSent(mode);
    uint8_t lowPower = 1;
    reply(l, modeQuery, &lowPower, 1);
    assert(!mode.online && !l.wdsStarted && !l.wdsSuspended && !l.network.address);
    assert(!l.queries[startQuery].done && !l.queries[settingsQuery].done);
    assert(l.ccWdsBound && l.ccWdsReconnects == 0);
    now = savedNow;
}

static void testImsDcm() {
    static_assert(QCOM_QRTR_MAX_LOCAL == 8u && QCOM_QRTR_MAX_REMOTE == 64u);
    static Link l;
    memset(&l, 0, sizeof l);
    imsDcmReset();
    qcom_qrtr_init(&l.router, 1, queuePacket, &l);
    l.router.hello_received = 1;
    l.router.remote_node = 2;
    l.router.remote_count = 1;
    l.router.remote[0] = { 1, 1, 2, 55 };
    assert(qcom_qrtr_add_service(&l.router, imsDcmService, imsDcmInstance, imsDcmHostPort, imsDcmRequest, &l) == 0);
    l.pending = 0;

    // Build IMSDCM Activate PDP (0x20) request for APN "ims", IPv4 (0), profile 3, sub 0, slot 1, inst 1.
    auto makeAct = [&](uint8_t *buf, uint32_t seq, uint32_t fam, uint32_t prof) -> uint32_t {
        unsigned n = 0;
        buf[n++] = QCOM_QMI_REQUEST; buf[n++] = 0x11; buf[n++] = 0x00;
        buf[n++] = 0x20; buf[n++] = 0x00; n += 2;
        buf[n++] = 0x01; buf[n++] = 20; buf[n++] = 0;
        buf[n++] = 3; buf[n++] = 'i'; buf[n++] = 'm'; buf[n++] = 's';
        auto p32 = [&](uint32_t v) { memcpy(buf + n, &v, 4); n += 4; };
        p32(0); p32(2); p32(fam); p32(prof);
        auto tlv32 = [&](uint8_t id, uint32_t v) { buf[n++] = id; buf[n++] = 4; buf[n++] = 0; p32(v); };
        tlv32(0x10, seq); tlv32(0x11, 0); tlv32(0x12, 1); tlv32(0x13, 1);
        const uint16_t tlen = uint16_t(n - 7);
        memcpy(buf + 5, &tlen, 2);
        return n;
    };
    uint8_t req[80];
    const uint32_t rlen = makeAct(req, 77, 0, 3);
    imsDcmRequest(&l, &l.router, imsDcmHostPort, 2, 99, req, rlen);
    assert(l.pending == 1 && !stalePacket(l.queue[0], nullptr) && l.queue[0].data[32] == QCOM_QMI_RESPONSE && l.queue[0].data[35] == 0x20);
    assert(word(l.queue[0].data + 42) == 0 && gImsDcm[0].accepted && gImsDcm[0].step == ImsWdsStep::BindSub);
    l.pending = 0; l.first = 0;

    // Step WDS state machine: BindSub -> BindMux -> SetFamily -> Start -> Settings -> Active.
    auto replyWds = [&](uint16_t msg, const uint8_t *extra, unsigned elen) {
        uint8_t pkt[64];
        memset(pkt, 0, sizeof pkt);
        unsigned n = 0;
        pkt[n++] = QCOM_QMI_RESPONSE;
        pkt[n++] = uint8_t(gImsDcm[0].txn); pkt[n++] = uint8_t(gImsDcm[0].txn >> 8);
        pkt[n++] = uint8_t(msg); pkt[n++] = uint8_t(msg >> 8);
        const uint16_t tl = uint16_t(7 + elen);
        memcpy(pkt + n, &tl, 2); n += 2;
        pkt[n++] = 0x02; pkt[n++] = 4; pkt[n++] = 0; n += 4;
        if (extra && elen) { memcpy(pkt + n, extra, elen); n += elen; }
        imsDcmWdsReceive(l, imsWdsClientBase, 2, 55, pkt, n);
    };
    imsDcmPoll(l); assert(l.pending == 1 && !stalePacket(l.queue[0], nullptr) && l.queue[0].data[35] == 0xaf); l.pending = 0; l.first = 0;
    replyWds(0x00af, nullptr, 0);
    imsDcmPoll(l); assert(l.pending == 1 && !stalePacket(l.queue[0], nullptr) && l.queue[0].data[35] == 0xa2 && l.queue[0].data[42] == 5); l.pending = 0; l.first = 0;
    replyWds(0x00a2, nullptr, 0);
    imsDcmPoll(l); assert(l.pending == 1 && !stalePacket(l.queue[0], nullptr) && l.queue[0].data[35] == 0x4d && l.queue[0].data[42] == 4); l.pending = 0; l.first = 0;
    replyWds(0x004d, nullptr, 0);
    imsDcmPoll(l); assert(l.pending == 1 && !stalePacket(l.queue[0], nullptr) && l.queue[0].data[35] == 0x20 && l.queue[0].data[46] == 1 && l.queue[0].data[50] == 3 && l.queue[0].data[54] == 1); l.pending = 0; l.first = 0;
    const uint8_t htlv[] = { 0x01, 4, 0, 0xaa, 0xbb, 0xcc, 0xdd };
    replyWds(0x0020, htlv, sizeof htlv);
    imsDcmPoll(l); assert(l.pending == 1 && !stalePacket(l.queue[0], nullptr) && l.queue[0].data[35] == 0x2d); l.pending = 0; l.first = 0;
    const uint8_t ip4[] = { 0x1e, 4, 0, 1, 2, 0x10, 0x0a }; // 10.16.2.1 LE
    replyWds(0x002d, ip4, sizeof ip4);
    assert(gImsDcm[0].ready && !strcmp(gImsDcm[0].address, "10.16.2.1"));
    imsDcmPoll(l);
    assert(gImsDcm[0].indicated && l.pending == 1 && !stalePacket(l.queue[0], nullptr) && l.queue[0].data[32] == QCOM_QMI_INDICATION && l.queue[0].data[35] == 0x20);
    l.pending = 0; l.first = 0;

    // Clean deactivate sends WDS stop (0x21).
    const uint8_t deact[] = { QCOM_QMI_REQUEST, 0x12, 0, 0x21, 0, 11, 0, 0x01, 1, 0, 1, 0x10, 4, 0, 1, 0, 0, 0 };
    imsDcmRequest(&l, &l.router, imsDcmHostPort, 2, 99, deact, sizeof deact);
    assert(l.pending == 1 && l.queue[0].data[32] == QCOM_QMI_RESPONSE && l.queue[0].data[35] == 0x21 && gImsDcm[0].closing);
    l.pending = 0; l.first = 0;
    imsDcmPoll(l);
    assert(l.pending == 1 && l.queue[0].data[35] == 0x21 && gImsDcm[0].step == ImsWdsStep::Stopping);
    l.pending = 0; l.first = 0;
    replyWds(0x0021, nullptr, 0);
    imsDcmPoll(l);
    assert(!gImsDcm[0].accepted);
}

int main() {
    testImsDcm();
    testEmbeddedOwner();
    testCommCenterHybridWds();
    testFirmwareFlow();
    testStartupWake();
    testDiagCounts();
    testIpaPolicy();
    testConfigIndications();
    testPrimaryClients();
    testDataSession();
    testUnboundUsim();
    uint8_t roaming[] = {0x10,1,0,1,0x10,1,0,0};
    QcomQmiMessage m = {0,0,0,roaming,4};
    assert(roamingIndicator(m) == Roaming::Home);
    roaming[3] = 0;
    assert(roamingIndicator(m) == Roaming::Away);
    m.length = 8;
    assert(roamingIndicator(m) == Roaming::Unknown);
    m.length = 3;
    assert(roamingIndicator(m) == Roaming::Unknown);
    m.length = 0;
    assert(roamingIndicator(m) == Roaming::Unknown);
    testPowerEvent();
    testDomains();
    testStorage();
    testShutdown();
    static Link l;
    testLocator(l);
    qcom_qrtr_init(&l.router,1,queuePacket,&l);
    l.router.hello_received = 1;
    l.router.remote_count = 1;
    l.router.remote[0] = {3,1,2,20};
    auto &nas = l.queries[1];
    uint8_t searching[] = {2,2,2,0,0};
    uint8_t attached[] = {1,1,1,0,1,8};
    for (unsigned i = 0; i < 3; ++i) {
        sendQuery(l,nas);
        reply(l,1,searching,sizeof searching);
        assert(!nas.waiting && nas.refresh == (i < 2));
        now += 4999;
        issueQueries(l);
        assert(!l.pending);
        ++now;
    }
    issueQueries(l);
    assert(nas.done && !l.pending);
    l.router.remote[0].port++;
    sendQuery(l,nas);
    reply(l,1,searching,sizeof searching);
    reply(l,1,attached,sizeof attached,true);
    assert(nas.done && !nas.refresh);

    l.router.remote[0] = {11,1,2,21};
    auto &uim = l.queries[0];
    auto &events = l.queries[uimEvents];
    sendQuery(l,events);
    const auto *sub = l.queue[l.first].data;
    assert(word(sub+20) == 14 && sub[35] == 0x2e && sub[39] == 1 && word(sub+42) == 0x11);
    const uint8_t mask[] = {0x11,0,0,0};
    reply(l,uimEvents,mask,3);
    assert(events.waiting);
    uint8_t card[29] = {};
    card[8] = card[9] = card[14] = 1;
    card[15] = 2;
    sendQuery(l,uim);
    reply(l,0,card,sizeof card - 1);
    assert(uim.waiting);
    reply(l,0,card,sizeof card);
    assert(uim.refresh);
    auto &slots = l.queries[slotQuery];
    sendQuery(l,slots);
    uint8_t physical[] = {2, 2,0,0,0, 1,0,0,0, 1,2,0,0,
                             1,0,0,0, 0,0,0,0, 0,0};
    uint32_t present, active, unknown;
    assert(physicalSlots(physical,sizeof physical,present,active,unknown));
    assert(present == 1 && active == 1 && !unknown);
    reply(l,slotQuery,physical,sizeof physical-1);
    assert(slots.waiting);
    reply(l,slotQuery,physical,sizeof physical);
    assert(slots.done);
    const auto beforeSlots = slotsSeen;
    reply(l,uimEvents,physical,sizeof physical,true,0x48);
    assert(slotsSeen == beforeSlots + 1);
    assert(events.waiting && uim.refresh);
    reply(l,uimEvents,mask,4);
    assert(events.done && !events.waiting);
    now += 5000;
    sendQuery(l,uim);
    card[16] = 7;
    reply(l,uimEvents,card,sizeof card,true,0x32);
    assert(uim.waiting && !uim.done);
    card[16] = 1;
    reply(l,0,card,sizeof card);
    assert(!uim.done && uim.refresh);
    card[16] = 7;
    const auto beforeCards = cardsSeen;
    reply(l,uimEvents,card,sizeof card,true,0x32);
    assert(cardsSeen == beforeCards + 1);
    assert(events.done && !events.waiting && uim.done);
    ZornMpss::Rmtfs storage = {};
    l.storage = &storage;
    l.router.remote[0] = {3,1,2,23};
    sendQuery(l,nas);
    reply(l,servingQuery,attached,sizeof attached);
    auto &signal = l.queries[signalQuery];
    sendQuery(l,signal);
    assert(l.queue[l.first].data[35] == 0x4f && !l.queries[scanQuery].queued);
    uint8_t powers[] = {0x14,6,0,0,0,0xa0,0xff,0,0,0x17,4,0,0x92,0xff,0,0};
    QcomQmiMessage measurements = {0,0,0,powers,sizeof powers};
    int lte, nr;
    assert(signalPower(measurements,lte,nr) && lte == -96 && nr == -110);
    reply(l,signalQuery,powers+3,5);
    assert(signal.waiting && !signal.done);
    reply(l,signalQuery,powers+3,6);
    assert(!signal.waiting && signal.done);
    powers[12] = 0; powers[13] = 0x80;
    assert(signalPower(measurements,lte,nr) && !nr);
    powers[1] = 4;
    assert(!signalPower(measurements,lte,nr));
    reply(l,servingQuery,searching,sizeof searching,true);
    issueQueries(l);
    assert(!l.pending);
    nas.attempts = 4;
    l.queries[modeQuery].online = true;
    // Keep the DMS server present for the scan.
    l.router.remote_count = 2;
    l.router.remote[1] = {2,1,l.router.remote_node,24};
    for (auto i : {modeQuery,onlineQuery,eventQuery,selectionQuery}) {
        l.queries[i].node = l.router.remote_node;
        l.queries[i].port = 24;
        l.queries[i].done = true;
    }
    auto installUim = [&] {
        // Simulate the UIM snapshot from a live service.
        l.router.remote_count = 3;
        l.router.remote[2] = {11,1,l.router.remote_node,25};
        for (auto i : {cardQuery,slotQuery,uimEvents}) {
            l.queries[i].node = l.router.remote_node;
            l.queries[i].port = 25;
            l.queries[i].done = true;
        }
        l.queries[cardQuery].usimReady = true;
    l.queries[eventQuery].done = true;
    l.queries[selectionQuery].node = 2; l.queries[selectionQuery].port = 103;
    l.queries[selectionQuery].done = true;
        l.queries[cardQuery].inserted = true;
    };
    installUim();
    auto &scan = l.queries[scanQuery];
    sendQuery(l,scan);
    const auto *pkt = l.queue[l.first].data;
    assert(word(pkt+20) == 11 && pkt[35] == 0x21 && pkt[39] == 0x10 && pkt[42] == 0x14);
    l.scanSent = true;
    const uint8_t list[] = {2,0, 1,0,2,0,1,1,'X', 3,0,4,0,2,0};
    unsigned count;
    assert(networkCount(list,sizeof list,count) && count == 2);
    reply(l,scanQuery,list,sizeof list-1);
    assert(scan.waiting);
    reply(l,scanQuery,list,sizeof list);
    assert(scan.done && !scan.waiting);
    ++l.router.remote[0].port;
    sendQuery(l,nas);
    issueQueries(l);
    assert(!l.pending);

    l.router.remote[0] = l.router.remote[1];
    l.router.remote_count = 1;
    auto &mode = l.queries[modeQuery];
    auto &set = l.queries[onlineQuery];
    mode = set = {};
    sendQuery(l,mode);
    uint8_t value = 6;
    reply(l,modeQuery,&value,1);
    issueQueries(l);
    assert(!l.pending && !mode.canEnable);
    mode = {};
    sendQuery(l,mode);
    value = 3;
    reply(l,modeQuery,&value,1);
    assert(mode.canEnable);
    l.queries[cardQuery].usimReady = false;
    issueQueries(l);
    assert(!l.pending);
    installUim();
    sendQuery(l,set);
    pkt = l.queue[l.first].data;
    assert(word(pkt+20) == 11 && pkt[35] == 0x2e && pkt[39] == 1 && pkt[42] == 0);
    l.ipaReady = l.dataSetup = true;
    reply(l,onlineQuery,&value,0,false,0,52);
    assert(!set.done && set.tryLow && mode.refresh);
    now+=5000;
    sendQuery(l,mode);
    reply(l,modeQuery,&value,1);
    sendQuery(l,set);
    assert(l.queue[l.first].data[42]==1);
    reply(l,onlineQuery,&value,0);
    assert(!set.done && !set.tryLow && set.lowAccepted && mode.refresh);
    now+=2000;
    sendQuery(l,mode);
    value=1;
    reply(l,modeQuery,&value,1);
    sendQuery(l,set);
    assert(l.queue[l.first].data[42]==0);
    reply(l,onlineQuery,&value,0);
    assert(set.done && !mode.done);
    sendQuery(l,mode);
    value = 0;
    reply(l,modeQuery,&value,1);
    assert(mode.online && !mode.canEnable);
    {
        Packet bridged = {};
        bridged.bytes = QCOM_QRTR_HEADER + 8u;
        const uint32_t hdr[8] = {1u, QCOM_QRTR_DATA, 5u, 0x4001u, 0u, 8u, 0u, 0x4002u};
        memcpy(bridged.data, hdr, sizeof hdr);
        assert(!stalePacket(bridged, nullptr));
        assert(!queuedQuery(l, bridged));
    }
}
