// SPDX-License-Identifier: BSD-2-Clause-Patent
// QRTR IMSDCM (0x302, ver 1) server and dedicated IMS WDS bearer for K80 MPSS.
// Adapted from UniXNU/drivers/QcomSdx70Baseband/owner/XiguaImsDcm{Activation.h,Bearer.inc}.
// Uses dedicated mux IDs (5..6), never colliding with en1 (2) or pdp_ip0..3 (1..4).
#ifndef ZORN_MPSS_IMSDCM_INC
#define ZORN_MPSS_IMSDCM_INC

constexpr uint32_t imsDcmService = 0x302u;
constexpr uint32_t imsDcmInstance = 1u;
constexpr uint32_t imsDcmHostPort = 0x4027u;
constexpr uint32_t imsWdsClientBase = 0x4028u;
constexpr unsigned imsDcmSlots = 2u;
constexpr uint8_t imsMuxBase = 5u;
static_assert(imsMuxBase > 4u, "IMS bearers keep dedicated mux IDs outside pdp_ip0..3");
static_assert(imsWdsClientBase + imsDcmSlots <= ccBase, "IMSDCM ports overlap QMUX client range");

constexpr bool imsDcmWdsPort(uint32_t port) {
    return port >= imsWdsClientBase && port < imsWdsClientBase + imsDcmSlots;
}

constexpr uint16_t kImsDcmActivate = 0x0020u;
constexpr uint16_t kImsDcmDeactivate = 0x0021u;
constexpr uint16_t kImsErrInternal = 3u, kImsErrNoNetwork = 13u, kImsErrCallFailed = 14u;
constexpr uint16_t kImsErrMissing = 17u, kImsErrBusy = 23u, kImsErrInvalid = 48u;
constexpr uint16_t kImsErrUnsupported = 94u, kImsErrAborted = 97u;

enum class ImsWdsStep : uint8_t {
    Idle = 0,
    BindSub,
    BindMux,
    SetFamily,
    Start,
    Settings,
    Active,
    Stopping,
    Done,
};

struct ImsDcmActivation {
    const uint8_t *apn;
    unsigned apnBytes;
    uint32_t apnType, rat, ipFamily, profile;
    uint32_t sequence, subscription, simSlot, instance;
    unsigned optionalFields;
};

struct ImsDcmSlot {
    uint32_t reqNode, reqPort;
    uint32_t sequence, instance;
    uint32_t wdsNode, wdsPort, pktHandle;
    uint16_t txn;
    uint8_t ipFamily, profile, slotIndex;
    uint16_t failure;
    uint64_t deadline;
    ImsWdsStep step;
    bool accepted, waiting, closing, ready, indicated;
    char address[40];
};

static ImsDcmSlot gImsDcm[imsDcmSlots];

inline uint32_t imsRd32(const uint8_t *p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
inline void imsWr16(uint8_t *p, uint16_t v) {
    p[0] = uint8_t(v); p[1] = uint8_t(v >> 8);
}
inline void imsTlv(uint8_t *b, unsigned &used, uint8_t id, uint32_t v, unsigned w) {
    b[used++] = id;
    imsWr16(b + used, uint16_t(w));
    used += 2u;
    for (unsigned i = 0; i < w; ++i) b[used++] = uint8_t(v >> (8u * i));
}
inline unsigned imsResult(uint8_t *b, uint8_t type, uint16_t txn, uint16_t msg, uint16_t err) {
    b[0] = type;
    imsWr16(b + 1u, txn);
    imsWr16(b + 3u, msg);
    unsigned used = QCOM_QMI_HEADER;
    imsTlv(b, used, 0x02u, err ? (1u | (uint32_t(err) << 16)) : 0u, 4u);
    return used;
}

inline bool imsDcmParseActivate(const QcomQmiMessage &m, ImsDcmActivation &out) {
    if (m.type != QCOM_QMI_REQUEST || m.message != kImsDcmActivate || !m.tlvs) return false;
    ImsDcmActivation parsed{};
    uint32_t *const words[] = { &parsed.sequence, &parsed.subscription, &parsed.simSlot, &parsed.instance };
    unsigned at = 0u, present = 0u;
    while (at < m.length) {
        if (m.length - at < 3u) return false;
        const uint8_t *f = m.tlvs + at;
        const unsigned type = f[0], bytes = unsigned(f[1]) | (unsigned(f[2]) << 8);
        const uint8_t *val = f + 3u;
        at += 3u;
        if (bytes > m.length - at) return false;
        at += bytes;
        if (type == 1u) {
            if ((present & 1u) || bytes < 17u || val[0] > 100u || bytes != 17u + val[0]) return false;
            parsed.apn = val + 1u;
            parsed.apnBytes = val[0];
            const uint8_t *tail = parsed.apn + parsed.apnBytes;
            parsed.apnType = imsRd32(tail);
            parsed.rat = imsRd32(tail + 4u);
            parsed.ipFamily = imsRd32(tail + 8u);
            parsed.profile = imsRd32(tail + 12u);
            present |= 1u;
        } else if (type >= 0x10u && type <= 0x13u) {
            const unsigned idx = type - 0x10u, bit = 2u << idx;
            if ((present & bit) || bytes != 4u) return false;
            *words[idx] = imsRd32(val);
            present |= bit;
        }
    }
    if (!(present & 1u)) return false;
    parsed.optionalFields = present >> 1u;
    out = parsed;
    return true;
}

inline int imsDcmReply(QcomQrtr *q, uint32_t local, uint32_t node, uint32_t port,
                       const QcomQmiMessage &m, uint16_t err,
                       uint8_t pdpId = 0u, uint32_t instance = 0u,
                       const ImsDcmActivation *act = nullptr) {
    uint8_t reply[36];
    unsigned used = imsResult(reply, QCOM_QMI_RESPONSE, m.transaction, m.message, err);
    if (!err && act) {
        imsTlv(reply, used, 0x10u, pdpId, 1u);
        imsTlv(reply, used, 0x11u, act->sequence, 4u);
        imsTlv(reply, used, 0x12u, act->instance, 4u);
    } else if (!err && m.message == kImsDcmDeactivate) {
        imsTlv(reply, used, 0x10u, pdpId, 1u);
        imsTlv(reply, used, 0x11u, instance, 4u);
    }
    imsWr16(reply + 5u, uint16_t(used - QCOM_QMI_HEADER));
    return qcom_qrtr_send_data(q, local, node, port, reply, used);
}

inline bool imsDcmIndicate(QcomQrtr *q, const ImsDcmSlot &p) {
    const uint8_t pdpId = uint8_t(p.slotIndex + 1u);
    uint8_t pkt[96];
    unsigned used = imsResult(pkt, QCOM_QMI_INDICATION, uint16_t(pdpId), kImsDcmActivate, p.failure);
    imsTlv(pkt, used, 0x01u, pdpId, 1u);
    imsTlv(pkt, used, 0x10u, p.sequence, 4u);
    if (!p.failure) {
        unsigned alen = 0u;
        while (alen < sizeof(p.address) - 1u && p.address[alen]) ++alen;
        if (!alen || used + 8u + alen > sizeof(pkt)) return false;
        pkt[used++] = 0x11u;
        imsWr16(pkt + used, uint16_t(5u + alen));
        used += 2u;
        const uint32_t fam = (p.ipFamily == 6u) ? 1u : 0u;
        for (unsigned i = 0; i < 4u; ++i) pkt[used++] = uint8_t(fam >> (8u * i));
        pkt[used++] = uint8_t(alen);
        memcpy(pkt + used, p.address, alen);
        used += alen;
    }
    imsTlv(pkt, used, 0x12u, p.instance, 4u);
    imsWr16(pkt + 5u, uint16_t(used - QCOM_QMI_HEADER));
    if (qcom_qrtr_send_data(q, imsDcmHostPort, p.reqNode, p.reqPort, pkt, used)) return false;
    mpssLog("K80 MPSS IMSDCM ind slot=%u err=%u fam=%u addr=%s\n",
            p.slotIndex + 1u, p.failure, p.ipFamily, p.failure ? "-" : p.address);
    return true;
}

inline void imsDcmReset() {
    memset(gImsDcm, 0, sizeof gImsDcm);
}

inline void imsDcmRequest(void *, QcomQrtr *q, uint32_t port, uint32_t node, uint32_t from,
                          const uint8_t *data, uint32_t length) {
    QcomQmiMessage m{};
    if (qcom_qmi_parse(data, length, &m) || m.length + QCOM_QMI_HEADER != length) return;
    if (m.message == kImsDcmDeactivate) {
        uint32_t bytes = 0;
        const uint8_t *id = qcom_qmi_tlv(&m, 0x01u, &bytes);
        if (!id || bytes != 1u || *id < 1u || *id > imsDcmSlots) {
            (void)imsDcmReply(q, port, node, from, m, kImsErrInvalid);
            return;
        }
        auto &p = gImsDcm[*id - 1u];
        if (!p.accepted || node != p.reqNode || from != p.reqPort) {
            (void)imsDcmReply(q, port, node, from, m, kImsErrInvalid);
            return;
        }
        uint32_t sz = 0;
        if (const uint8_t *inst = qcom_qmi_tlv(&m, 0x10u, &sz)) {
            if (sz != 4u || imsRd32(inst) != p.instance) {
                (void)imsDcmReply(q, port, node, from, m, kImsErrInvalid);
                return;
            }
        }
        if (!imsDcmReply(q, port, node, from, m, 0u, *id, p.instance)) p.closing = true;
        return;
    }
    if (m.message != kImsDcmActivate) {
        (void)imsDcmReply(q, port, node, from, m, kImsErrUnsupported);
        return;
    }
    ImsDcmActivation act{};
    if (!imsDcmParseActivate(m, act) || act.optionalFields != 15u) {
        mpssLog("K80 MPSS IMSDCM bad activate opt=0x%x\n", act.optionalFields);
        (void)imsDcmReply(q, port, node, from, m, kImsErrMissing);
        return;
    }
    const uint32_t profile = act.profile & 0xffffu;
    const uint32_t profileType = act.profile >> 16u;
    const bool isIms = act.apnBytes == 3u &&
        (act.apn[0] | 0x20u) == 'i' &&
        (act.apn[1] | 0x20u) == 'm' &&
        (act.apn[2] | 0x20u) == 's';
    mpssLog("K80 MPSS IMSDCM req ims=%u apn_len=%u type=%u rat=%u fam=%u prof=%u/%x sub=%u slot=%u inst=%u\n",
            unsigned(isIms), act.apnBytes, act.apnType, act.rat, act.ipFamily,
            profile, profileType, act.subscription, act.simSlot, act.instance);
    if (!isIms || act.apnType != 0u || (act.rat != 1u && act.rat != 2u) ||
        act.ipFamily > 1u || !profile || profile > 255u ||
        (profileType && profileType != 0xffffu) ||
        act.subscription >= imsDcmSlots || act.simSlot != act.subscription + 1u ||
        (act.instance != 1u && act.instance != 2u && act.instance != 3u)) {
        (void)imsDcmReply(q, port, node, from, m, kImsErrUnsupported);
        return;
    }
    const unsigned slot = act.subscription;
    const uint8_t pdpId = uint8_t(slot + 1u);
    auto &p = gImsDcm[slot];
    if (p.accepted && p.step == ImsWdsStep::Done && p.indicated) p = {};
    if (p.accepted) {
        const bool dup = p.step != ImsWdsStep::Done && !p.closing &&
            node == p.reqNode && from == p.reqPort &&
            act.sequence == p.sequence && act.instance == p.instance &&
            profile == p.profile && (act.ipFamily ? 6u : 4u) == p.ipFamily;
        (void)imsDcmReply(q, port, node, from, m, dup ? 0u : kImsErrBusy,
                          dup ? pdpId : 0u, 0u, dup ? &act : nullptr);
        return;
    }
    if (imsDcmReply(q, port, node, from, m, 0u, pdpId, 0u, &act)) return;
    p = {};
    p.accepted = true;
    p.slotIndex = uint8_t(slot);
    p.reqNode = node;
    p.reqPort = from;
    p.sequence = act.sequence;
    p.instance = act.instance;
    p.ipFamily = act.ipFamily ? 6u : 4u;
    p.profile = uint8_t(profile);
    p.step = ImsWdsStep::BindSub;
    mpssLog("K80 MPSS IMSDCM accepted slot=%u fam=%u prof=%u mux=%u\n",
            slot + 1u, p.ipFamily, p.profile, unsigned(imsMuxBase + slot));
}

inline void imsDcmFormatV4(char *out, size_t cap, uint32_t addr) {
    // QMI WDS IPv4 TLV 0x1e is little-endian host order (same as ZornMpssQmi NetworkSettings).
    snprintf(out, cap, "%u.%u.%u.%u",
             (addr >> 24) & 0xffu, (addr >> 16) & 0xffu, (addr >> 8) & 0xffu, addr & 0xffu);
}

inline void imsDcmFormatV6(char *out, size_t cap, const uint8_t *ip) {
    unsigned g[8];
    for (unsigned i = 0; i < 8u; ++i) g[i] = (unsigned(ip[i * 2u]) << 8) | ip[i * 2u + 1u];
    snprintf(out, cap, "%x:%x:%x:%x:%x:%x:%x:%x", g[0], g[1], g[2], g[3], g[4], g[5], g[6], g[7]);
}

inline void imsDcmWdsReceive(Link &l, uint32_t localPort, uint32_t node, uint32_t fromPort,
                             const uint8_t *body, uint32_t bytes) {
    if (!imsDcmWdsPort(localPort)) return;
    auto &p = gImsDcm[localPort - imsWdsClientBase];
    if (!p.accepted || p.step == ImsWdsStep::Done || node != p.wdsNode || fromPort != p.wdsPort) return;
    QcomQmiMessage m{};
    if (qcom_qmi_parse(body, bytes, &m) || m.length + QCOM_QMI_HEADER != bytes) return;
    if (m.type == QCOM_QMI_INDICATION && m.message == 0x0022u) {
        uint32_t vlen = 0;
        const uint8_t *v = qcom_qmi_tlv(&m, 0x01u, &vlen);
        if (v && vlen == 2u && p.ready && (v[0] != 2u || v[1] != 0u)) p.closing = true;
        return;
    }
    if (!p.waiting || m.type != QCOM_QMI_RESPONSE || m.transaction != p.txn) return;
    p.waiting = false;
    uint32_t rlen = 0;
    const uint8_t *res = qcom_qmi_tlv(&m, 0x02u, &rlen);
    const uint16_t err = (res && rlen == 4u && word(res) != 0u) ? uint16_t(word(res) >> 16u) : 0u;
    mpssLog("K80 MPSS IMSDCM WDS rx slot=%u step=%u msg=0x%x err=%u\n",
            p.slotIndex + 1u, unsigned(p.step), unsigned(m.message), err);
    switch (p.step) {
    case ImsWdsStep::BindSub:
        if (err) mpssLog("K80 MPSS IMSDCM WDS bind_sub slot=%u err=%u (continuing)\n", p.slotIndex + 1u, err);
        p.step = ImsWdsStep::BindMux;
        break;
    case ImsWdsStep::BindMux:
        if (err) {
            mpssLog("K80 MPSS IMSDCM WDS bind_mux slot=%u err=%u\n", p.slotIndex + 1u, err);
            p.failure = err;
            p.step = ImsWdsStep::Done;
        } else {
            p.step = ImsWdsStep::SetFamily;
        }
        break;
    case ImsWdsStep::SetFamily:
        if (err) {
            mpssLog("K80 MPSS IMSDCM WDS set_family slot=%u err=%u\n", p.slotIndex + 1u, err);
            p.failure = err;
            p.step = ImsWdsStep::Done;
        } else {
            p.step = ImsWdsStep::Start;
        }
        break;
    case ImsWdsStep::Start:
        if (err) {
            uint32_t clen = 0, vlen = 0;
            const uint8_t *ce = qcom_qmi_tlv(&m, 0x10u, &clen);
            const uint8_t *ve = qcom_qmi_tlv(&m, 0x11u, &vlen);
            mpssLog("K80 MPSS IMSDCM WDS start slot=%u err=%u end=%u verb=%u/%u\n",
                    p.slotIndex + 1u, err,
                    (ce && clen == 2u) ? (unsigned(ce[0]) | (unsigned(ce[1]) << 8)) : 0u,
                    (ve && vlen == 4u) ? (unsigned(ve[0]) | (unsigned(ve[1]) << 8)) : 0u,
                    (ve && vlen == 4u) ? (unsigned(ve[2]) | (unsigned(ve[3]) << 8)) : 0u);
            p.failure = err;
            p.step = ImsWdsStep::Done;
        } else {
            uint32_t hlen = 0;
            const uint8_t *h = qcom_qmi_tlv(&m, 0x01u, &hlen);
            if (!h || hlen != 4u) {
                p.failure = kImsErrCallFailed;
                p.step = ImsWdsStep::Done;
            } else {
                p.pktHandle = word(h);
                p.step = ImsWdsStep::Settings;
                mpssLog("K80 MPSS IMSDCM WDS started slot=%u handle=%x\n", p.slotIndex + 1u, p.pktHandle);
            }
        }
        break;
    case ImsWdsStep::Settings:
        if (err) {
            p.failure = err;
            p.closing = true;
        } else if (p.ipFamily == 4u) {
            uint32_t alen = 0;
            const uint8_t *a = qcom_qmi_tlv(&m, 0x1eu, &alen);
            if (a && alen == 4u) {
                imsDcmFormatV4(p.address, sizeof p.address, word(a));
                p.ready = true;
                p.step = ImsWdsStep::Active;
            } else {
                p.failure = kImsErrCallFailed;
                p.closing = true;
            }
        } else {
            uint32_t alen = 0;
            const uint8_t *a = qcom_qmi_tlv(&m, 0x25u, &alen);
            if (a && alen == 17u && a[16] <= 128u) {
                imsDcmFormatV6(p.address, sizeof p.address, a);
                p.ready = true;
                p.step = ImsWdsStep::Active;
            } else {
                p.failure = kImsErrCallFailed;
                p.closing = true;
            }
        }
        break;
    case ImsWdsStep::Stopping:
        p.pktHandle = 0u;
        p.step = ImsWdsStep::Done;
        break;
    default:
        break;
    }
    (void)l;
}

inline void imsDcmPeerLost(uint32_t service, uint32_t node, uint32_t port) {
    if (service != 1u) return;
    for (auto &p : gImsDcm) {
        if (p.accepted && p.step != ImsWdsStep::Done && p.wdsNode == node && p.wdsPort == port) {
            p.waiting = false;
            p.pktHandle = 0u;
            if (!p.failure) p.failure = kImsErrAborted;
            p.step = ImsWdsStep::Done;
        }
    }
}

inline void imsDcmPoll(Link &l) {
    const uint64_t now = mach_absolute_time();
    const int wdsIdx = qcom_qrtr_find_remote(&l.router, 1u);
    for (unsigned s = 0; s < imsDcmSlots; ++s) {
        auto &p = gImsDcm[s];
        if (!p.accepted) continue;
        if (p.step == ImsWdsStep::Done && p.indicated) {
            p = {};
            continue;
        }
        if (l.stopping && !p.closing && p.step != ImsWdsStep::Done) p.closing = true;
        if (p.closing && !p.waiting && p.step != ImsWdsStep::Done && p.step != ImsWdsStep::Stopping) {
            if (p.pktHandle && wdsIdx >= 0 && l.router.remote[wdsIdx].node == p.wdsNode &&
                l.router.remote[wdsIdx].port == p.wdsPort) {
                if (!++l.transaction) ++l.transaction;
                p.txn = l.transaction;
                uint8_t req[14] = { QCOM_QMI_REQUEST, uint8_t(p.txn), uint8_t(p.txn >> 8),
                                    0x21u, 0x00u, 7u, 0x00u, 0x01u, 4u, 0x00u,
                                    uint8_t(p.pktHandle), uint8_t(p.pktHandle >> 8),
                                    uint8_t(p.pktHandle >> 16), uint8_t(p.pktHandle >> 24) };
                if (!qcom_qrtr_send_data(&l.router, imsWdsClientBase + s, p.wdsNode, p.wdsPort, req, sizeof req)) {
                    p.waiting = true;
                    p.step = ImsWdsStep::Stopping;
                    clock_interval_to_deadline(5000, kMillisecondScale, &p.deadline);
                } else {
                    p.step = ImsWdsStep::Done;
                }
            } else {
                p.step = ImsWdsStep::Done;
            }
        }
        if (p.waiting && now >= p.deadline) {
            p.waiting = false;
            mpssLog("K80 MPSS IMSDCM WDS timeout slot=%u step=%u\n", s + 1u, unsigned(p.step));
            if (p.step == ImsWdsStep::BindSub) {
                p.step = ImsWdsStep::BindMux;
            } else {
                if (!p.failure) p.failure = kImsErrNoNetwork;
                p.step = (p.pktHandle && !p.closing) ? (p.closing = true, ImsWdsStep::Active) : ImsWdsStep::Done;
            }
        }
        if (!p.waiting && !p.closing && p.step != ImsWdsStep::Active && p.step != ImsWdsStep::Done) {
            if (wdsIdx < 0 || !l.router.hello_received) continue;
            const auto &srv = l.router.remote[wdsIdx];
            if (!p.wdsPort) { p.wdsNode = srv.node; p.wdsPort = srv.port; }
            if (!++l.transaction) ++l.transaction;
            p.txn = l.transaction;
            uint8_t req[64];
            unsigned len = 0u;
            if (p.step == ImsWdsStep::BindSub) {
                // QMI_WDS_BIND_SUBSCRIPTION (0x00AF), TLV 0x01: 1=PRIMARY, 2=SECONDARY.
                const uint32_t sub = s + 1u;
                const uint8_t pkt[] = { QCOM_QMI_REQUEST, uint8_t(p.txn), uint8_t(p.txn >> 8),
                                        0xafu, 0x00u, 7u, 0x00u, 0x01u, 4u, 0x00u,
                                        uint8_t(sub), 0u, 0u, 0u };
                memcpy(req, pkt, sizeof pkt);
                len = sizeof pkt;
            } else if (p.step == ImsWdsStep::BindMux) {
                const uint8_t pkt[] = { QCOM_QMI_REQUEST, uint8_t(p.txn), uint8_t(p.txn >> 8),
                                        0xa2u, 0x00u, 15u, 0x00u,
                                        0x11u, 1u, 0u, uint8_t(imsMuxBase + s),
                                        0x10u, 8u, 0u, 4u, 0u, 0u, 0u, 1u, 0u, 0u, 0u };
                memcpy(req, pkt, sizeof pkt);
                len = sizeof pkt;
            } else if (p.step == ImsWdsStep::SetFamily) {
                const uint8_t pkt[] = { QCOM_QMI_REQUEST, uint8_t(p.txn), uint8_t(p.txn >> 8),
                                        0x4du, 0x00u, 4u, 0x00u, 0x01u, 1u, 0u, p.ipFamily };
                memcpy(req, pkt, sizeof pkt);
                len = sizeof pkt;
            } else if (p.step == ImsWdsStep::Start) {
                // QMI_WDS_START_NETWORK_INTERFACE (0x0020): 0x19 ip_fam, 0x30 tech=3GPP, 0x31 profile, 0x35 call_type=EMBEDDED.
                const uint8_t pkt[] = { QCOM_QMI_REQUEST, uint8_t(p.txn), uint8_t(p.txn >> 8),
                                        0x20u, 0x00u, 16u, 0x00u,
                                        0x19u, 1u, 0u, p.ipFamily,
                                        0x30u, 1u, 0u, 1u,
                                        0x31u, 1u, 0u, p.profile,
                                        0x35u, 1u, 0u, 1u };
                memcpy(req, pkt, sizeof pkt);
                len = sizeof pkt;
            } else if (p.step == ImsWdsStep::Settings) {
                const uint8_t pkt[] = { QCOM_QMI_REQUEST, uint8_t(p.txn), uint8_t(p.txn >> 8),
                                        0x2du, 0x00u, 7u, 0x00u, 0x10u, 4u, 0u, 0x10u, 0xa3u, 0u, 0u };
                memcpy(req, pkt, sizeof pkt);
                len = sizeof pkt;
            }
            if (len && !qcom_qrtr_send_data(&l.router, imsWdsClientBase + s, p.wdsNode, p.wdsPort, req, len)) {
                if (p.step == ImsWdsStep::BindSub)
                    mpssLog("K80 MPSS IMSDCM WDS tx slot=%u step=%u node=%u port=%u\n",
                            s + 1u, unsigned(p.step), p.wdsNode, p.wdsPort);
                p.waiting = true;
                clock_interval_to_deadline(p.step == ImsWdsStep::Start ? 15000 : 5000, kMillisecondScale, &p.deadline);
            }
        }
        if (!p.indicated && (p.ready || p.failure || p.step == ImsWdsStep::Done)) {
            if (!p.ready && !p.failure) p.failure = kImsErrAborted;
            p.indicated = imsDcmIndicate(&l.router, p);
        }
        if (p.step == ImsWdsStep::Done && p.indicated) p = {};
    }
}

#endif // ZORN_MPSS_IMSDCM_INC
