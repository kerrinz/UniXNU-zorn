/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* The IPC router link to the audio DSP (GLINK channel "IPCRTR", which the DSP opens), the service locator on it, and
 * sysmon notifications telling the ADSP when the modem (MPSS) comes up. Everything runs in the DSP worker thread's
 * callbacks: each packet is handled at once and any answer is queued with houji_adsp_send, so nothing here waits. */
#include <stddef.h>
#include <stdint.h>
#include "QcomQrtr.h"
#include "HoujiAdsp.h"
#ifdef ZORN_SENSORS27
#include "ZornSensors.h"
#include <libkern/libkern.h>
#endif

extern void zorn_mpss_log_line(const char *line) __attribute__((weak_import));
extern int zorn_mpss_qrtr_bridge_server(uint32_t type, uint32_t service, uint32_t instance, uint32_t node, uint32_t port) __attribute__((weak_import));
extern int zorn_mpss_qrtr_bridge_pkt(const uint8_t *pkt, uint32_t len) __attribute__((weak_import));

/* [0] stage (1 channel registered, 2 link up, 3 the DSP's hello, negative: registration failed), [1] packets in, [2] data packets in,
 * [3] bad packets, [4] packets out, [5] sends refused, [6] locator requests, [7] locator answers, [8] the DSP's node, [9] services the
 * DSP announced, [10] link ups, [11] link downs, [12] data for ports we do not have, [13] the last locator request's service name
 * length | its first byte << 8 */
volatile int32_t native_qrtr_stats[16];
/* the services the DSP announced, as service:instance in hex */
char native_qrtr_text[96];

enum {
    kLocalNode = 1u,
    kLocatorPort = 1u,
    kSysmonClientPort = 0x4014u,
    kSsctlService = 43u,
    kSsctlPreferredInstance = 0x1402u,
    kSsctlEventMsg = 0x25u,
    kSsctlLegacyEventMsg = 0x23u,
};

static const char *const kAudio[] = {"avs/audio", NULL};
static const char *const kGps[] = {"gps/gps_service", NULL};
static const char *const kOem[] = {"oempd/srv1", NULL};

/* Own modem_a / modemfirmware_a service manifests, matching ZornMpssQmi.inc. */
static const QcomPdDomain kDomains[] = {
    {"msm/adsp/audio_pd", 74, kAudio},
    {"msm/adsp/root_pd", 74, NULL},
    {"msm/adsp/sensor_pd", 74, NULL},
    {"msm/adsp/charger_pd", 74, NULL},
    {"msm/modem/root_pd", 180, kGps},
    {"msm/modem/oem_pd", 180, kOem},
};

static QcomQrtr gQrtr;
static HoujiAdspChannel *gChannel;
static volatile int32_t gModemUpPending;
static uint8_t gModemSysmonSent;
static uint8_t gModemSysmonLegacy;
static uint8_t gModemSysmonDone;
static uint16_t gSysmonTxn;
static uint32_t gSysmonNode;
static uint32_t gSysmonPort;
static uint32_t gSysmonInst;

static uint32_t rd32_le(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put32_le(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void hex(char *out, unsigned *at, unsigned cap, uint32_t value)
{
    char digits[8];
    unsigned n = 0;
    do {digits[n++] = "0123456789abcdef"[value & 15]; value >>= 4;} while (value && n < 8);
    while (n && *at + 1 < cap) out[(*at)++] = digits[--n];
}

static void put_str(char *out, unsigned *at, unsigned cap, const char *s)
{
    while (*s && *at + 1u < cap) out[(*at)++] = *s++;
}

static void put_dec(char *out, unsigned *at, unsigned cap, unsigned value)
{
    char digits[10];
    unsigned n = 0;
    do { digits[n++] = (char)('0' + (value % 10u)); value /= 10u; } while (value && n < 10u);
    while (n && *at + 1u < cap) out[(*at)++] = digits[--n];
}

static void qrtr_log_sysmon(unsigned msg, unsigned inst, unsigned result, unsigned error)
{
    char buf[192];
    unsigned at = 0;
    if (!zorn_mpss_log_line) return;
    put_str(buf, &at, sizeof buf, "K80 ADSP sysmon modem event=0x");
    hex(buf, &at, sizeof buf, msg);
    put_str(buf, &at, sizeof buf, " inst=0x");
    hex(buf, &at, sizeof buf, inst);
    put_str(buf, &at, sizeof buf, " result=");
    put_dec(buf, &at, sizeof buf, result);
    put_str(buf, &at, sizeof buf, " error=");
    put_dec(buf, &at, sizeof buf, error);
    put_str(buf, &at, sizeof buf, " node=");
    put_dec(buf, &at, sizeof buf, gQrtr.hello_received ? gQrtr.remote_node : 0xffffffffu);
    put_str(buf, &at, sizeof buf, " svcs=");
    put_str(buf, &at, sizeof buf, native_qrtr_text);
    buf[at] = 0;
    zorn_mpss_log_line(buf);
}

static void qrtr_log_bridge_srv(const char *dir, uint32_t svc, uint32_t inst, int rc)
{
    char buf[160];
    unsigned at = 0;
    if (!zorn_mpss_log_line) return;
    put_str(buf, &at, sizeof buf, "K80 QRTR bridge srv ");
    put_str(buf, &at, sizeof buf, dir);
    put_str(buf, &at, sizeof buf, " svc=0x");
    hex(buf, &at, sizeof buf, svc);
    put_str(buf, &at, sizeof buf, " inst=0x");
    hex(buf, &at, sizeof buf, inst);
    put_str(buf, &at, sizeof buf, " rc=");
    if (rc < 0) { put_str(buf, &at, sizeof buf, "-"); put_dec(buf, &at, sizeof buf, (unsigned)(-rc)); }
    else put_dec(buf, &at, sizeof buf, (unsigned)rc);
    buf[at] = 0;
    zorn_mpss_log_line(buf);
}

static void qrtr_log_bridge_pkt(const char *dir, uint32_t type, uint32_t sn, uint32_t sp,
                                uint32_t dn, uint32_t dp, uint32_t sz, int rc)
{
    char buf[160];
    unsigned at = 0;
    if (!zorn_mpss_log_line) return;
    put_str(buf, &at, sizeof buf, "K80 QRTR bridge pkt ");
    put_str(buf, &at, sizeof buf, dir);
    put_str(buf, &at, sizeof buf, " type=");
    put_dec(buf, &at, sizeof buf, type);
    put_str(buf, &at, sizeof buf, " src=");
    put_dec(buf, &at, sizeof buf, sn);
    put_str(buf, &at, sizeof buf, ":");
    put_dec(buf, &at, sizeof buf, sp);
    put_str(buf, &at, sizeof buf, " dst=");
    put_dec(buf, &at, sizeof buf, dn);
    put_str(buf, &at, sizeof buf, ":");
    put_dec(buf, &at, sizeof buf, dp);
    put_str(buf, &at, sizeof buf, " len=");
    put_dec(buf, &at, sizeof buf, sz);
    put_str(buf, &at, sizeof buf, " rc=");
    if (rc < 0) { put_str(buf, &at, sizeof buf, "-"); put_dec(buf, &at, sizeof buf, (unsigned)(-rc)); }
    else put_dec(buf, &at, sizeof buf, (unsigned)rc);
    buf[at] = 0;
    zorn_mpss_log_line(buf);
}

static void qrtr_log_replay(uint32_t total, uint32_t sent)
{
    char buf[160];
    unsigned at = 0;
    if (!zorn_mpss_log_line) return;
    put_str(buf, &at, sizeof buf, "K80 QRTR bridge replay adsp->mpss total=");
    put_dec(buf, &at, sizeof buf, total);
    put_str(buf, &at, sizeof buf, " sent=");
    put_dec(buf, &at, sizeof buf, sent);
    buf[at] = 0;
    zorn_mpss_log_line(buf);
}

static void qrtr_log_drop_big(uint32_t len)
{
    static uint32_t dropped = 0u;
    char buf[160];
    unsigned at = 0;
    if (!zorn_mpss_log_line || dropped >= 8u) return;
    dropped++;
    put_str(buf, &at, sizeof buf, "K80 QRTR bridge drop big mpss->adsp len=");
    put_dec(buf, &at, sizeof buf, len);
    buf[at] = 0;
    zorn_mpss_log_line(buf);
}

static int send(void *context, const uint8_t *packet, uint32_t length)
{
    (void)context;
    return houji_adsp_send(gChannel, packet, length) ? -1 : 0;
}

static void counters(void)
{
    native_qrtr_stats[1] = (int32_t)gQrtr.rx_packets;
    native_qrtr_stats[2] = (int32_t)gQrtr.rx_data;
    native_qrtr_stats[3] = (int32_t)gQrtr.rx_bad;
    native_qrtr_stats[4] = (int32_t)gQrtr.tx_packets;
    native_qrtr_stats[5] = (int32_t)gQrtr.tx_refused;
    native_qrtr_stats[8] = gQrtr.hello_received ? (int32_t)gQrtr.remote_node : -1;
    native_qrtr_stats[9] = (int32_t)gQrtr.remote_count;
    native_qrtr_stats[12] = (int32_t)gQrtr.rx_unrouted;
    if (gQrtr.hello_received && native_qrtr_stats[0] == 2) native_qrtr_stats[0] = 3;
    unsigned at = 0;
    const unsigned cap = sizeof native_qrtr_text;
    for (uint32_t i = 0; i < gQrtr.remote_count && at + 4 < cap; ++i) {
        if (at) native_qrtr_text[at++] = ' ';
        hex(native_qrtr_text, &at, cap, gQrtr.remote[i].service);
        if (at + 1 < cap) native_qrtr_text[at++] = ':';
        hex(native_qrtr_text, &at, cap, gQrtr.remote[i].instance);
    }
    native_qrtr_text[at] = 0;
}

static int find_adsp_ssctl(uint32_t *out_node, uint32_t *out_port, uint32_t *out_inst)
{
    int found = -1;
    for (uint32_t i = 0; i < gQrtr.remote_count; ++i) {
        if (gQrtr.remote[i].service != kSsctlService) continue;
        if (gQrtr.remote[i].instance == kSsctlPreferredInstance) {
            found = (int)i;
            break;
        }
        if (found < 0) found = (int)i;
    }
    if (found < 0) return -1;
    *out_node = gQrtr.remote[found].node;
    *out_port = gQrtr.remote[found].port;
    *out_inst = gQrtr.remote[found].instance;
    return 0;
}

static void try_send_modem_sysmon(void)
{
    if (!__atomic_load_n(&gModemUpPending, __ATOMIC_ACQUIRE)) return;
    if (gModemSysmonSent || gModemSysmonDone) return;
    if (!gChannel || !gQrtr.hello_received) return;

    uint32_t node = 0, port = 0, inst = 0;
    if (find_adsp_ssctl(&node, &port, &inst) != 0) return;

    if (!++gSysmonTxn) ++gSysmonTxn;
    const uint8_t msg = gModemSysmonLegacy ? kSsctlLegacyEventMsg : kSsctlEventMsg;
    const uint8_t event[] = {
        0, (uint8_t)gSysmonTxn, (uint8_t)(gSysmonTxn >> 8),
        msg, 0, gModemSysmonLegacy ? 23u : 30u, 0,
        1, 6, 0, 5, 'm', 'o', 'd', 'e', 'm',
        2, 4, 0, 1, 0, 0, 0,    /* AFTER_POWERUP */
        3, 4, 0, 0, 0, 0, 0,    /* transaction_id */
        0x10, 4, 0, 0, 0, 0, 0  /* FORCED */
    };
    int rc;
    if (!gModemSysmonLegacy) {
        rc = qcom_qrtr_send_data(&gQrtr, kSysmonClientPort, node, port, event, sizeof event);
    } else {
        uint8_t legacy[30];
        for (unsigned i = 0; i < 23u; ++i) legacy[i] = event[i];
        for (unsigned i = 0; i < 7u; ++i) legacy[23u + i] = event[30u + i];
        rc = qcom_qrtr_send_data(&gQrtr, kSysmonClientPort, node, port, legacy, sizeof legacy);
    }
    if (rc == 0) {
        gSysmonNode = node;
        gSysmonPort = port;
        gSysmonInst = inst;
        gModemSysmonSent = 1;
    }
}

static void handle_sysmon_reply(uint32_t src_node, uint32_t src_port, const uint8_t *data, uint32_t size)
{
    if (!gModemSysmonSent || src_node != gSysmonNode || src_port != gSysmonPort) return;
    QcomQmiMessage m;
    uint32_t bytes = 0;
    if (qcom_qmi_parse(data, size, &m) != 0) return;
    if (m.type != QCOM_QMI_RESPONSE || m.transaction != gSysmonTxn) return;
    const unsigned expected = gModemSysmonLegacy ? kSsctlLegacyEventMsg : kSsctlEventMsg;
    if (m.message != expected) return;
    const uint8_t *res = qcom_qmi_tlv(&m, 0x02u, &bytes);
    if (!res || bytes != 4u) return;
    const uint32_t word = rd32_le(res);
    const unsigned outcome = word & 0xffffu;
    const unsigned error = word >> 16;
    qrtr_log_sysmon(expected, gSysmonInst, outcome, error);
    gModemSysmonSent = 0;
    if (outcome == 1u && !gModemSysmonLegacy) {
        gModemSysmonLegacy = 1;
        try_send_modem_sysmon();
    } else {
        gModemSysmonDone = 1;
    }
}

static void send_resume_tx(uint32_t src_node, uint32_t src_port)
{
    uint8_t packet[QCOM_QRTR_HEADER + 20u];
    const uint32_t vals[5] = {QCOM_QRTR_RESUME_TX, src_node, src_port, 0u, 0u};
    const uint32_t hdr[8] = {1u, QCOM_QRTR_RESUME_TX, gQrtr.local_node, QCOM_QRTR_PORT_CTRL,
                             0u, 20u, gQrtr.remote_node, QCOM_QRTR_PORT_CTRL};
    for (unsigned i = 0; i < 8u; ++i) {
        packet[i * 4u + 0u] = (uint8_t)hdr[i];
        packet[i * 4u + 1u] = (uint8_t)(hdr[i] >> 8);
        packet[i * 4u + 2u] = (uint8_t)(hdr[i] >> 16);
        packet[i * 4u + 3u] = (uint8_t)(hdr[i] >> 24);
    }
    for (unsigned i = 0; i < 5u; ++i) {
        const unsigned o = QCOM_QRTR_HEADER + i * 4u;
        packet[o + 0u] = (uint8_t)vals[i];
        packet[o + 1u] = (uint8_t)(vals[i] >> 8);
        packet[o + 2u] = (uint8_t)(vals[i] >> 16);
        packet[o + 3u] = (uint8_t)(vals[i] >> 24);
    }
    if (!send(NULL, packet, sizeof packet)) {
        gQrtr.tx_packets++;
        gQrtr.resumes_sent++;
    } else {
        gQrtr.tx_refused++;
    }
}

static void locator(void *context, QcomQrtr *q, uint32_t port, uint32_t node, uint32_t from, const uint8_t *data, uint32_t length)
{
    (void)context;
    static uint32_t logged = 0u;
    uint8_t answer[480];
    QcomQmiMessage m;
    uint32_t size = 0;
    const uint8_t *name = NULL;
    native_qrtr_stats[6]++;
    if (!qcom_qmi_parse(data, length, &m)) {
        name = qcom_qmi_tlv(&m, 0x01, &size);
        if (name) native_qrtr_stats[13] = (int32_t)(size | (size ? (uint32_t)name[0] << 8 : 0));
    }
    const uint32_t n = qcom_servloc_answer(kDomains, sizeof kDomains / sizeof kDomains[0], data, length, answer, sizeof answer);
    if (zorn_mpss_log_line && logged < 16u) {
        char buf[160];
        unsigned at = 0;
        const unsigned total = (n >= 19u && answer[14] == 0x10u) ? ((unsigned)answer[17] | ((unsigned)answer[18] << 8)) : 0u;
        uint32_t nlen = size;
        while (nlen && name && !name[nlen - 1u]) --nlen;
        if (nlen > 48u) nlen = 48u;
        logged++;
        put_str(buf, &at, sizeof buf, "K80 ADSP servloc q=");
        if (name && nlen) {
            for (uint32_t i = 0; i < nlen && at + 1u < sizeof buf; ++i) {
                const uint8_t c = name[i];
                buf[at++] = (c >= 0x20u && c < 0x7fu) ? (char)c : '?';
            }
        } else {
            put_str(buf, &at, sizeof buf, "?");
        }
        put_str(buf, &at, sizeof buf, " total=");
        put_dec(buf, &at, sizeof buf, total);
        put_str(buf, &at, sizeof buf, " len=");
        put_dec(buf, &at, sizeof buf, n);
        buf[at] = 0;
        zorn_mpss_log_line(buf);
    }
    if (n && !qcom_qrtr_send_data(q, port, node, from, answer, n)) native_qrtr_stats[7]++;
}

static void linkState(void *context, int up)
{
    (void)context;
#ifdef ZORN_SENSORS27
    zorn_sns_reset(&gQrtr);
#endif
    if (up) {
        native_qrtr_stats[10]++;
        /* a fresh link: forget the old one's hello and services, keep ours */
        gQrtr.hello_sent = gQrtr.hello_received = 0;
        gQrtr.remote_count = 0;
        gQrtr.remote_node = QCOM_QRTR_NODE_BROADCAST;
        gModemSysmonSent = 0;
        gModemSysmonLegacy = 0;
        gModemSysmonDone = 0;
        native_qrtr_stats[0] = 2;
        qcom_qrtr_start(&gQrtr);
    } else {
        native_qrtr_stats[11]++;
        native_qrtr_stats[0] = 1;
    }
    counters();
}

void zorn_adsp_qrtr_replay_to_mpss(void)
{
    if (!zorn_mpss_qrtr_bridge_server || !gQrtr.hello_received) return;
    uint32_t sent = 0u;
    for (uint32_t i = 0; i < gQrtr.remote_count; ++i) {
        if (zorn_mpss_qrtr_bridge_server(QCOM_QRTR_NEW_SERVER,
                                         gQrtr.remote[i].service,
                                         gQrtr.remote[i].instance,
                                         gQrtr.remote[i].node,
                                         gQrtr.remote[i].port) == 0) {
            sent++;
        }
    }
    qrtr_log_replay(gQrtr.remote_count, sent);
}

static uint32_t gMpssSrvTotal;
static uint32_t gMpssSrvOk;
static uint32_t gMpssSrvFail;
static uint32_t gMpssSrvBatchLines;
static uint32_t gMpssSrvBatchCount;
static unsigned gMpssSrvBufLen;
static char gMpssSrvBuf[144];

static void qrtr_flush_mpss_srv_batch(void)
{
    if (!gMpssSrvBatchCount || !zorn_mpss_log_line) return;
    if (gMpssSrvBatchLines < 8u) {
        gMpssSrvBuf[gMpssSrvBufLen] = 0;
        zorn_mpss_log_line(gMpssSrvBuf);
        gMpssSrvBatchLines++;
    }
    gMpssSrvBatchCount = 0u;
    gMpssSrvBufLen = 0u;
}

int zorn_adsp_qrtr_bridge_server(uint32_t type, uint32_t service, uint32_t instance, uint32_t node, uint32_t port)
{
    uint8_t pkt[52];
    if (!gChannel || !gQrtr.hello_received) return -1;
    if (type != QCOM_QRTR_NEW_SERVER && type != QCOM_QRTR_DEL_SERVER) return -1;
    put32_le(pkt + 0u, 1u);
    put32_le(pkt + 4u, type);
    put32_le(pkt + 8u, kLocalNode);
    put32_le(pkt + 12u, QCOM_QRTR_PORT_CTRL);
    put32_le(pkt + 16u, 0u);
    put32_le(pkt + 20u, 20u);
    put32_le(pkt + 24u, gQrtr.remote_node);
    put32_le(pkt + 28u, QCOM_QRTR_PORT_CTRL);
    put32_le(pkt + 32u, type);
    put32_le(pkt + 36u, service);
    put32_le(pkt + 40u, instance);
    put32_le(pkt + 44u, node);
    put32_le(pkt + 48u, port);
    const int rc = send(NULL, pkt, sizeof pkt);
    if (rc == 0) gQrtr.tx_packets++;
    else gQrtr.tx_refused++;
    counters();
    gMpssSrvTotal++;
    if (rc == 0) {
        gMpssSrvOk++;
        if (gMpssSrvBatchLines < 8u) {
            if (!gMpssSrvBatchCount) {
                gMpssSrvBufLen = 0u;
                put_str(gMpssSrvBuf, &gMpssSrvBufLen, sizeof gMpssSrvBuf, "K80 QRTR bridge mpss->adsp svcs:");
            }
            if (gMpssSrvBufLen + 20u >= sizeof gMpssSrvBuf) {
                qrtr_flush_mpss_srv_batch();
                if (gMpssSrvBatchLines < 8u) {
                    put_str(gMpssSrvBuf, &gMpssSrvBufLen, sizeof gMpssSrvBuf, "K80 QRTR bridge mpss->adsp svcs:");
                }
            }
            if (gMpssSrvBatchLines < 8u) {
                put_str(gMpssSrvBuf, &gMpssSrvBufLen, sizeof gMpssSrvBuf, type == QCOM_QRTR_DEL_SERVER ? " -" : " ");
                hex(gMpssSrvBuf, &gMpssSrvBufLen, sizeof gMpssSrvBuf, service);
                put_str(gMpssSrvBuf, &gMpssSrvBufLen, sizeof gMpssSrvBuf, ":");
                hex(gMpssSrvBuf, &gMpssSrvBufLen, sizeof gMpssSrvBuf, instance);
                gMpssSrvBatchCount++;
                if (gMpssSrvBatchCount >= 10u) {
                    qrtr_flush_mpss_srv_batch();
                }
            }
        }
    } else {
        gMpssSrvFail++;
        if (gMpssSrvFail <= 8u) {
            qrtr_log_bridge_srv("mpss->adsp", service, instance, rc);
        }
    }
    return rc;
}

int zorn_adsp_qrtr_bridge_pkt(const uint8_t *pkt, uint32_t len)
{
    static uint32_t notifLogged = 0u;
    static uint32_t otherLogged = 0u;
    if (!gChannel || !gQrtr.hello_received || !pkt || len < QCOM_QRTR_HEADER) return -1;
    if (rd32_le(pkt + 24u) != gQrtr.remote_node) return -1;
    if (len > HOUJI_ADSP_MAX_MESSAGE) {
        qrtr_log_drop_big(len);
        return -1;
    }
    qrtr_flush_mpss_srv_batch();
    const int rc = send(NULL, pkt, len);
    if (rc == 0) gQrtr.tx_packets++;
    else gQrtr.tx_refused++;
    counters();
    const uint32_t sp = rd32_le(pkt + 12u);
    const uint32_t dp = rd32_le(pkt + 28u);
    const int isNotif = (sp == 20u || dp == 20u);
    if (isNotif ? (notifLogged < 6u) : (otherLogged < 24u)) {
        if (isNotif) notifLogged++;
        else otherLogged++;
        qrtr_log_bridge_pkt("mpss->adsp", rd32_le(pkt + 4u),
                            rd32_le(pkt + 8u), sp,
                            rd32_le(pkt + 24u), dp,
                            rd32_le(pkt + 20u), rc);
    }
    return rc;
}

static void linkReceive(void *context, const uint8_t *data, uint32_t length)
{
    (void)context;
    static uint32_t notifLogged = 0u;
    static uint32_t otherLogged = 0u;
    static uint32_t srvLogged = 0u;
    if (length >= QCOM_QRTR_HEADER && rd32_le(data) == 1u) {
        const uint32_t type = rd32_le(data + 4u);
        const uint32_t src_node = rd32_le(data + 8u);
        const uint32_t src_port = rd32_le(data + 12u);
        const uint32_t confirm = rd32_le(data + 16u);
        const uint32_t size = rd32_le(data + 20u);
        const uint32_t dst_node = rd32_le(data + 24u);
        const uint32_t dst_port = rd32_le(data + 28u);
        if ((type == QCOM_QRTR_DATA || type == QCOM_QRTR_RESUME_TX) &&
            dst_node != kLocalNode && size <= length - QCOM_QRTR_HEADER) {
            qrtr_flush_mpss_srv_batch();
            gQrtr.rx_packets++;
            if (type == QCOM_QRTR_DATA) gQrtr.rx_data++;
            const int rc = zorn_mpss_qrtr_bridge_pkt ? zorn_mpss_qrtr_bridge_pkt(data, length) : -1;
            const int isNotif = (src_port == 20u || dst_port == 20u);
            if (isNotif ? (notifLogged < 6u) : (otherLogged < 24u)) {
                if (isNotif) notifLogged++;
                else otherLogged++;
                qrtr_log_bridge_pkt("adsp->mpss", type, src_node, src_port, dst_node, dst_port, size, rc);
            }
            counters();
            return;
        }
#ifdef ZORN_SENSORS27
        if (type == QCOM_QRTR_BYE) zorn_sns_reset(&gQrtr);
        if (zorn_sns_stats[0] && type == QCOM_QRTR_DATA && dst_port == kSnsPort && size <= length - QCOM_QRTR_HEADER) {
            gQrtr.rx_packets++;
            gQrtr.rx_data++;
            zorn_sns_receive(src_node, src_port, data + QCOM_QRTR_HEADER, size);
            // RESUME_TX identifies the local endpoint whose receive window reopened.
            if (confirm) send_resume_tx(dst_node, dst_port);
            counters();
            return;
        }
#endif
        if (type == QCOM_QRTR_DATA && dst_port == kSysmonClientPort && size <= length - QCOM_QRTR_HEADER) {
            gQrtr.rx_packets++;
            gQrtr.rx_data++;
            handle_sysmon_reply(src_node, src_port, data + QCOM_QRTR_HEADER, size);
            if (confirm) send_resume_tx(src_node, src_port);
            counters();
            return;
        }
    }
    qcom_qrtr_receive(&gQrtr, data, length);
    if (length >= QCOM_QRTR_HEADER + 20u && rd32_le(data) == 1u) {
        const uint32_t type = rd32_le(data + 4u);
        const uint32_t size = rd32_le(data + 20u);
        if ((type == QCOM_QRTR_NEW_SERVER || type == QCOM_QRTR_DEL_SERVER) &&
            size >= 20u && size <= length - QCOM_QRTR_HEADER && rd32_le(data + 32u) == type) {
            const uint32_t svc = rd32_le(data + 36u);
            const uint32_t inst = rd32_le(data + 40u);
            const uint32_t snode = rd32_le(data + 44u);
            const uint32_t sport = rd32_le(data + 48u);
#ifdef ZORN_SENSORS27
            if ((svc || inst || snode || sport) && snode != kLocalNode) {
                if (type == QCOM_QRTR_NEW_SERVER)
                    printf("[ZORN27] adsp qrtr: %x:%x@%x:%x\n", svc, inst, snode, sport);
                if (svc == kSnsService)
                    zorn_sns_server(snode, sport, type == QCOM_QRTR_NEW_SERVER);
            }
#endif
            if (zorn_mpss_qrtr_bridge_server && (svc || inst || snode || sport) && snode != kLocalNode) {
                const int rc = zorn_mpss_qrtr_bridge_server(type, svc, inst, snode, sport);
                if (rc == 0 && srvLogged < 16u) {
                    srvLogged++;
                    qrtr_log_bridge_srv("adsp->mpss", svc, inst, rc);
                }
            }
        }
    }
    counters();
    try_send_modem_sysmon();
}

void zorn_adsp_notify_modem_up(void)
{
    __atomic_store_n(&gModemUpPending, 1, __ATOMIC_RELEASE);
    try_send_modem_sysmon();
}

void houji_qrtr_start(void)
{
    static const HoujiAdspClient client = {linkState, linkReceive};
    qcom_qrtr_init(&gQrtr, kLocalNode, send, NULL);
    qcom_qrtr_add_service(&gQrtr, QCOM_SERVLOC_SERVICE, QCOM_SERVLOC_INSTANCE, kLocatorPort, locator, NULL);
    unsigned intent = 1024;
#ifdef ZORN_SENSORS27
    zorn_sns_reset(&gQrtr);
    if (zorn_sns_stats[0]) intent = 4096;
#endif
    gChannel = houji_adsp_channel("IPCRTR", intent, 8, 0, &client, NULL);
    native_qrtr_stats[0] = gChannel ? 1 : -1;
}
