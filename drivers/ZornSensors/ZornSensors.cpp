// SPDX-License-Identifier: BSD-2-Clause-Patent
// SEE wire format and integer codec adapted from UniXNU-caihong/package/PadSensors.cpp.
// All session changes run on the ADSP worker. Only the CDC snapshot is shared.
#include "ZornSensors.h"
#include "SensorsHid.h"
#include "SensorsFixed.h"
#include "SensorsOrient.h"
#include "SensorsCompass.h"
#include <string.h>
#ifdef ZORN_SNS_HOST
#include <stdio.h>
#else
#include <pexpert/pexpert.h>
#include <libkern/libkern.h>
#endif

// State: 0 disabled, 1 waiting for SNS_CLIENT, 2 looking up, 3 configured,
// 4 receiving accel + gyro. Then SUID count, accel/gyro counts, raw XYZ in mg,
// orientation transitions and Fusion6 reports accepted by HID.
volatile int32_t zorn_sns_stats[9];

namespace {
constexpr uint64_t lookup = 0xababababababababULL;
constexpr uint16_t kSscMsgReq = 0x20;
const char *const names[] = {"accel", "gyro", "mag", "ambient_light", "proximity", "mag_cal"};
constexpr unsigned count = sizeof(names) / sizeof(names[0]);
constexpr unsigned magCal = count - 1; // SEE-only, no HID service
struct Suid {
    uint64_t lo, hi;
    bool valid() const { return lo || hi; }
    bool operator==(Suid other) const { return lo == other.lo && hi == other.hi; }
};
struct Session {
    QcomQrtr *router;
    uint32_t node, port;
    uint16_t txn;
    Suid ids[count];
    bool subscribed[count];
    int32_t magCount;
    bool loggedCompass, loggedBias;
    bool varint;
} session;

SnsCompass compass;
SnsFusion fusion;
SnoState orientation;
int delivered;

inline uint16_t le16(const uint8_t *p) { return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8)); }
inline uint32_t le32(const uint8_t *p) { return static_cast<uint32_t>(le16(p)) | (static_cast<uint32_t>(le16(p + 2)) << 16); }
inline uint64_t le64(const uint8_t *p) { return static_cast<uint64_t>(le32(p)) | (static_cast<uint64_t>(le32(p + 4)) << 32); }
inline void put16(uint8_t *p, uint32_t v) { p[0] = static_cast<uint8_t>(v); p[1] = static_cast<uint8_t>(v >> 8); }
struct PbWriter {
    uint8_t *buf;
    uint32_t pos, cap;
    bool err;
    void putByte(uint8_t v) { if (pos < cap) buf[pos++] = v; else err = true; }
    void putVarint(uint64_t v) {
        do {
            uint8_t b = static_cast<uint8_t>(v & 0x7fu);
            v >>= 7;
            if (v) b |= 0x80u;
            putByte(b);
        } while (v);
    }
    void putFixed32(uint32_t v) {
        for (int i = 0; i < 4; ++i) putByte(static_cast<uint8_t>(v >> (8 * i)));
    }
    void putFixed64(uint64_t v) {
        for (int i = 0; i < 8; ++i) putByte(static_cast<uint8_t>(v >> (8 * i)));
    }
    void putBytes(uint32_t field, const void *data, uint32_t len) {
        putVarint((static_cast<uint64_t>(field) << 3) | 2u);
        putVarint(len);
        if (len <= cap - pos) {
            if (len) memcpy(buf + pos, data, len);
            pos += len;
        } else {
            err = true;
        }
    }
};

struct PbReader {
    const uint8_t *buf;
    uint32_t pos, len;
    bool readVarint(uint64_t &out) {
        out = 0;
        for (unsigned shift = 0; shift < 64u && pos < len; shift += 7u) {
            const uint8_t b = buf[pos++];
            if (shift == 63 && b > 1) return false;
            out |= static_cast<uint64_t>(b & 0x7fu) << shift;
            if (!(b & 0x80u)) return true;
        }
        return false;
    }
    bool readFixed32(uint32_t &out) {
        if (pos + 4u > len) return false;
        out = le32(buf + pos);
        pos += 4u;
        return true;
    }
    bool readFixed64(uint64_t &out) {
        if (pos + 8u > len) return false;
        out = le64(buf + pos);
        pos += 8u;
        return true;
    }
};

bool sendSscRequest(uint64_t suidLo, uint64_t suidHi, uint32_t msgId, const uint8_t *inner, uint32_t innerLen, uint32_t batchPeriodUs)
{
    uint8_t suidBuf[24];
    PbWriter ws{suidBuf, 0, sizeof(suidBuf), false};
    ws.putVarint((1u << 3) | 1u); ws.putFixed64(suidLo);
    ws.putVarint((2u << 3) | 1u); ws.putFixed64(suidHi);

    uint8_t suspBuf[16];
    PbWriter wsu{suspBuf, 0, sizeof(suspBuf), false};
    wsu.putVarint((1u << 3) | 0u); wsu.putVarint(1u); // SNS_STD_CLIENT_PROCESSOR_APSS = 1
    wsu.putVarint((2u << 3) | 0u); wsu.putVarint(0u); // SNS_CLIENT_DELIVERY_WAKEUP = 0

    uint8_t reqBuf[128];
    PbWriter wr{reqBuf, 0, sizeof(reqBuf), false};
    if (batchPeriodUs) {
        uint8_t batchBuf[16];
        PbWriter wb{batchBuf, 0, sizeof(batchBuf), false};
        wb.putVarint((1u << 3) | 0u); wb.putVarint(batchPeriodUs);
        wr.putBytes(1u, batchBuf, wb.pos);
    }
    if (inner && innerLen) wr.putBytes(2u, inner, innerLen);

    uint8_t pb[256];
    PbWriter w{pb, 0, sizeof(pb), false};
    w.putBytes(1u, suidBuf, ws.pos);
    if (session.varint) {
        w.putVarint((2u << 3) | 0u); w.putVarint(msgId);
    } else {
        w.putVarint((2u << 3) | 5u); w.putFixed32(msgId);
    }
    w.putBytes(3u, suspBuf, wsu.pos);
    w.putBytes(4u, reqBuf, wr.pos);
    if (ws.err || wsu.err || wr.err || w.err) return false;

    // Wrap in QMI SSC Control (0x0020): TLV 0x01 = uint16 len + protobuf bytes
    uint8_t qmi[320]{};
    const uint16_t tlvLen = static_cast<uint16_t>(2u + w.pos);
    qmi[0] = 0u; // QMI_REQUEST
    put16(qmi + 1, ++session.txn);
    put16(qmi + 3, kSscMsgReq);
    put16(qmi + 5, static_cast<uint16_t>(3u + tlvLen));
    qmi[7] = 0x01u;
    put16(qmi + 8, tlvLen);
    put16(qmi + 10, static_cast<uint16_t>(w.pos));
    memcpy(qmi + 12, pb, w.pos);
    return !qcom_qrtr_send_data(session.router, kSnsPort, session.node, session.port, qmi, 12 + w.pos);
}

void query()
{
    for (unsigned i = 0; i < count; ++i) {
        if (session.ids[i].valid() && (i == SNS_LIGHT || session.subscribed[i])) continue;
        const char *name = names[i];
        uint8_t data[40];
        PbWriter w{data, 0, sizeof(data), false};
        w.putBytes(1, name, static_cast<uint32_t>(strlen(name)));
        w.putVarint(16); w.putVarint(1); // register updates
        w.putVarint(24); w.putVarint(0); // all matching SUIDs
        if (!sendSscRequest(lookup, lookup, 512, data, w.pos, 0))
            printf("[ZORN27] sns: lookup send failed %s\n", name);
    }
}

// Length-delimited fields are bounded views into this packet, never retained.
struct Field {
    uint64_t tag, value;
    PbReader bytes;
    bool next(PbReader &r) {
        if (!r.readVarint(tag) || tag < 8) return false;
        uint32_t word;
        switch (tag & 7) {
        case 0: return r.readVarint(value);
        case 1: return r.readFixed64(value);
        case 2:
            if (!r.readVarint(value) || value > r.len - r.pos) return false;
            bytes = {r.buf + r.pos, 0, static_cast<uint32_t>(value)};
            r.pos += bytes.len;
            return true;
        case 5:
            if (!r.readFixed32(word)) return false;
            value = word;
            return true;
        default: return false;
        }
    }
};

Suid decodeId(PbReader r)
{
    Suid id{};
    unsigned seen = 0;
    Field f;
    while (r.pos < r.len) {
        if (!f.next(r)) return {};
        if (f.tag == 8 || f.tag == 9) { id.lo = f.value; seen |= 1; }
        if (f.tag == 16 || f.tag == 17) { id.hi = f.value; seen |= 2; }
    }
    return seen == 3 ? id : Suid{};
}

void suidResult(PbReader r)
{
    PbReader name{};
    Suid id{};
    Field f;
    while (r.pos < r.len) {
        if (!f.next(r)) return;
        if (f.tag == 10) name = f.bytes;
        if (f.tag == 18 && !id.valid()) id = decodeId(f.bytes);
    }
    if (name.len && !name.buf[name.len - 1]) --name.len;
    for (unsigned i = 0; i < count; ++i) {
        if (strlen(names[i]) != name.len || memcmp(names[i], name.buf, name.len)) continue;
        printf("[ZORN27] sns: %s suid=%016llx%016llx\n", names[i],
               (unsigned long long)id.hi, (unsigned long long)id.lo);
        if (!(session.ids[i] == id)) {
            zorn_sns_stats[1] = zorn_sns_stats[1] + int(id.valid()) - int(session.ids[i].valid());
            session.subscribed[i] = false;
            if ((i == SNS_MAG || i == magCal) && session.ids[i].valid()) {
                session.magCount = 0;
                session.loggedCompass = session.loggedBias = false;
                sns_compass_init(&compass);
            }
            session.ids[i] = id;
            if (i < 2) {
                zorn_sns_stats[2+i] = 0;
                zorn_sns_stats[0] = 2;
            }
        }
        if (i == SNS_LIGHT || !id.valid() || session.subscribed[i]) return;
        const uint8_t config[] = {0x0d, 0, 0, 0x48, 0x42}; // fixed32 50 Hz
        session.subscribed[i] = (i == SNS_PROX || i == magCal)
            ? sendSscRequest(id.lo, id.hi, 514, nullptr, 0, 0)
            : sendSscRequest(id.lo, id.hi, 513, config, sizeof(config), 20000);
        if (!session.subscribed[i]) printf("[ZORN27] sns: config send failed %s\n", names[i]);
        if (zorn_sns_stats[0] != 4 && session.subscribed[0] && session.subscribed[1]) zorn_sns_stats[0] = 3;
        return;
    }
}

void sample(unsigned i, PbReader r, uint64_t ticks)
{
    uint32_t bits[3], n = 0;
    int accuracy = i == magCal ? -1 : 0;
    Field f;
    while (r.pos < r.len) {
        if (!f.next(r)) return;
        if (f.tag == (i == magCal ? 32u : 16u)) {
            if (f.value > 3) return;
            accuracy = (int)f.value;
        }
        if (f.tag == 13) {
            if (n == 3) return;
            bits[n++] = static_cast<uint32_t>(f.value);
        }
        if (f.tag == 10) {
            if (f.bytes.len % 4 || f.bytes.len / 4 > 3 - n) return;
            while (n < 3 && f.bytes.readFixed32(bits[n])) ++n;
        }
    }
    if (n != 3 || accuracy < 0) return;
    int32_t raw[3];
    for (unsigned a = 0; a < 3; ++a) {
        if ((bits[a] & 0x7fffffff) >= 0x7f800000) return;
        raw[a] = i ? sfx_fixed(bits[a]) : sfx_accel_ios(bits[a]);
        if (raw[a] > 4096*65536 || raw[a] < -4096*65536) return;
    }
    if (!i) for (unsigned a = 0; a < 3; ++a)
        zorn_sns_stats[4+a] = (int32_t)(-(int64_t)raw[a]*1000 / 65536);
    // SEE already applies the K80 mounts. Upright is +Y in SEE and -Y
    // after sfx_accel_ios. Keep gyro and magnetic field in that same frame.
    if (i == magCal) {
        const bool first = !compass.mag_cal_valid, trusted = compass.has_trusted_mag_cal;
        sns_compass_set_mag_cal(&compass, raw, accuracy);
        if (first || (!trusted && compass.has_trusted_mag_cal))
            printf("[ZORN27] sns: mag_cal bias_q16=%d/%d/%d acc=%d trusted=%d\n",
                   raw[0], raw[1], raw[2], accuracy, (int)compass.has_trusted_mag_cal);
        return;
    }
    int32_t calibrated[3];
    const int32_t *v = raw;
    if (i == SNS_MAG) {
        // DeviceMotion needs raw + bias separately. Correct only the standalone HID vector.
        sns_compass_set_mag(&compass, raw, accuracy);
        if (compass.has_trusted_mag_cal && sns_compass_apply_mag_bias(&compass, raw, calibrated))
            v = calibrated;
        if (!session.loggedBias && compass.active_bias_src == SNS_COMPASS_BIAS_MAGCAL) {
            const auto *b = compass.active_bias;
            printf("[ZORN27] sns: mag_cal applied_q16=%d/%d/%d\n", b[0], b[1], b[2]);
            session.loggedBias = true;
        }
    }
    uint8_t report[109] = {1};
    for (unsigned a = 0; a < 3; ++a) {
        int32_t scaled = (int32_t)((int64_t)v[a]*10000 / 65536);
        memcpy(report+1+4*a, &scaled, 4);
    }
    int rc = zorn_hid27_report(i, report, 13);
    if (i == SNS_ACCEL) {
        sno_update(&orientation, v[0], v[1], v[2], ticks/19200);
        if (orientation.state != delivered) {
            uint8_t o[2];
            sns_hid_orient_report(orientation.state, o);
            if (!zorn_hid27_report(SNS_HID_ORIENT, o, 2)) {
                delivered = orientation.state;
                printf("[ZORN27] sns: orient=%d\n", delivered);
                if (zorn_sns_stats[7] < INT32_MAX) zorn_sns_stats[7] = zorn_sns_stats[7]+1;
            }
        }
        sns_fusion_accel(&fusion, v);
        sns_compass_set_accel(&compass, v);
        if (compass.mag_valid && !sns_compass_build_report(&compass, report+1, nullptr)) {
            // CLCompass7 can request either usage. Both carry the same
            // 88-byte payload plus 20 zero bytes, as in Fuxi 0117102.
            int motion = zorn_hid27_report(SNS_COMPASS, report, sizeof(report));
            int motion9 = zorn_hid27_report(SNS_MOTION9, report, sizeof(report));
            if (!session.loggedCompass) {
                printf("[ZORN27] sns: compass mag=%d heading_mdeg=%d hid8=%x hid4=%x\n",
                       session.magCount, compass.last_heading_mdeg, motion, motion9);
                session.loggedCompass = true;
            }
        }
    } else if (i == SNS_GYRO) {
        sns_compass_set_gyro_ts(&compass, v, ticks);
        if (sns_fusion_step(&fusion, v, ticks, report+1) &&
            !zorn_hid27_report(SNS_FUSION6, report, 61) && zorn_sns_stats[8] < INT32_MAX)
            zorn_sns_stats[8] = zorn_sns_stats[8]+1;
    }
    volatile int32_t &counter = i == SNS_MAG ? session.magCount : zorn_sns_stats[2+i];
    if (!counter) printf("[ZORN27] sns: first %s q16=%d/%d/%d hid=%x\n", names[i], v[0], v[1], v[2], rc);
    if (counter < INT32_MAX) counter = counter+1;
    if (zorn_sns_stats[2] && zorn_sns_stats[3]) zorn_sns_stats[0] = 4;
}

void events(PbReader packet)
{
    Field f;
    Suid id{};
    PbReader scan = packet;
    while (scan.pos < scan.len) {
        if (!f.next(scan)) return;
        if (f.tag == 10) id = decodeId(f.bytes);
    }
    if (!id.valid()) return;
    while (packet.pos < packet.len) {
        if (!f.next(packet)) return;
        if (f.tag != 18) continue;
        PbReader event = f.bytes, payload{};
        uint64_t msg = 0, ticks = 0;
        while (event.pos < event.len) {
            if (!f.next(event)) return;
            if (f.tag == 13 || f.tag == 8) msg = f.value;
            if (f.tag == 17 || f.tag == 16) ticks = f.value;
            if (f.tag == 26) payload = f.bytes;
        }
        if (id == Suid{lookup, lookup} && (msg == 768 || msg == 1024)) suidResult(payload);
        if ((msg == 769 || msg == 1031) && session.subscribed[SNS_PROX] && id == session.ids[SNS_PROX]) {
            while (payload.pos < payload.len) {
                if (!f.next(payload)) return;
                if (f.tag == 8 && f.value <= 1) {
                    const uint8_t prox[] = {1, static_cast<uint8_t>(f.value ? 255 : 0)};
                    zorn_hid27_report(SNS_PROX, prox, sizeof(prox));
                    break;
                }
            }
        }
        if (msg == 1022 && session.subscribed[magCal] && id == session.ids[magCal])
            sample(magCal, payload, ticks);
        if (msg == 1025)
            for (unsigned i = 0; i < 3; ++i)
                if (session.subscribed[i] && session.ids[i] == id) sample(i, payload, ticks);
    }
}
} // namespace

void zorn_sns_retry(void)
{
    if (session.port) query();
}

void zorn_sns_reset(QcomQrtr *router)
{
    unsigned enabled = 1;
#ifndef ZORN_SNS_HOST
    if (!PE_parse_boot_argn("sensors", &enabled, sizeof(enabled))) enabled = 0;
#endif
    sns_compass_init(&compass);
    sno_init(&orientation);
    fusion = {};
    delivered = 0;
    zorn_hid27_reset_orientation();
    session = {};
    session.router = router;
    for (auto &v : zorn_sns_stats) v = 0;
    zorn_sns_stats[0] = enabled == 1;
}

void zorn_sns_server(uint32_t node, uint32_t port, int added)
{
    if (!zorn_sns_stats[0] || !port) return;
    if (session.port) {
        if (!added && session.node == node && session.port == port) zorn_sns_reset(session.router);
        return;
    }
    if (!added) return;
    session.node = node;
    session.port = port;
    zorn_sns_stats[0] = 2;
    printf("[ZORN27] sns: SNS_CLIENT 190@%x:%x\n", node, port);
    query();
}

void zorn_sns_receive(uint32_t node, uint32_t port, const uint8_t *data, uint32_t length)
{
    if (!session.port || node != session.node || port != session.port) return;
    QcomQmiMessage m{};
    if (qcom_qmi_parse(data, length, &m)) return;
    uint32_t n = 0;
    if (m.type == 2 && m.message == kSscMsgReq) {
        const uint8_t tags[] = {0x02, 0x11};
        for (uint8_t tag : tags) {
            const uint8_t *result = qcom_qmi_tlv(&m, tag, &n);
            if (!result || n != 4 || !le32(result)) continue;
            printf("[ZORN27] sns: txn=%u error=%x\n", m.transaction, le32(result));
            if (!session.varint && !zorn_sns_stats[1]) {
                session.varint = true;
                query();
            }
            break;
        }
        return;
    }
    if (m.type != 4 || (m.message != 0x21 && m.message != 0x22)) return;
    const uint8_t *p = qcom_qmi_tlv(&m, 2, &n);
    if (!p || n < 2) return;
    if (le16(p) == n - 2) events({p + 2, 0, n - 2});
    else if (n >= 4 && le32(p) == n - 4) events({p + 4, 0, n - 4});
    else events({p, 0, n});
}
