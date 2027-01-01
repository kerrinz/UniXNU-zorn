// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornSensors.h"
#include "SensorsHid.h"
#include "SensorsOrient.h"
#include "SensorsCompass.h"
#include <cassert>
#include <cmath>
#include <cstring>
#include <vector>

using Bytes = std::vector<uint8_t>;
static unsigned requests, reports[SNS_HID_KINDS];

static unsigned expectedPose = 1;
static uint8_t compassReport[109];
static float lastHeading;
static int32_t axes[3][3];

static int sendPacket(void *, const uint8_t *p, uint32_t len)
{
    assert(len > 44 && p[12] == 0x15 && p[13] == 0x40 && p[24] == 2 && p[28] == 7);
    assert(p[32] == 0 && p[35] == 0x20 && p[39] == 1);
    assert(p[64] == 0x15 && p[65] == (requests < 12 ? 0 : requests >= 15 ? 2 : 1) && p[66] == 2);
    if (requests >= 12 && requests < 15) {
        const uint8_t rate[] = {0x0d, 0, 0, 0x48, 0x42};
        assert(!memcmp(p + 44 + p[42] - sizeof(rate), rate, sizeof(rate)));
    }
    ++requests;
    return 0;
}

void zorn_hid27_reset_orientation() {}

int zorn_hid27_report(unsigned i, const uint8_t *r, unsigned n)
{
    assert(i < SNS_HID_KINDS && r[0] == 1);
    ++reports[i];
    if (i == SNS_HID_ORIENT) assert(n == 2 && r[1] == 1 << expectedPose);
    else if (i == SNS_PROX) assert(n == 2 && r[1] == 255);
    else if (i == SNS_FUSION6) {
        assert(n == 61 && r[1] == 3 && r[2] == 4 && r[3] == 3);
        float q[4];
        memcpy(q, r+13, sizeof(q));
        assert(std::abs(q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3]-1) < 0.001);
    } else if (i == SNS_COMPASS) {
        assert(n == 109 && r[1] == 2 && r[2] == 5);
        memcpy(compassReport, r, n);
        float accuracy;
        memcpy(&accuracy, r+1+0x48, 4);
        assert(accuracy > 0 && accuracy <= 180);
        float heading;
        memcpy(&heading, r+1+0x44, 4);
        lastHeading = heading;
        assert(heading >= 0 && heading < 360);
        for (unsigned j = 89; j < n; ++j) assert(!r[j]);
    } else if (i == SNS_MOTION9) {
        assert(n == sizeof(compassReport) && !memcmp(r, compassReport, n));
        assert(reports[i] == reports[SNS_COMPASS]);
    } else {
        assert(i <= SNS_MAG && n == 13);
        memcpy(axes[i], r+1, 12);
    }
    return 0;
}

static void indicate(uint8_t id, uint16_t msg, Bytes payload, bool large = false, uint64_t ticks = 1)
{
    Bytes pb{10, 18, 9};
    pb.insert(pb.end(), 8, id);
    pb.push_back(17);
    pb.insert(pb.end(), 8, id);
    pb.insert(pb.end(), {18, uint8_t(payload.size()+16), 13, uint8_t(msg), uint8_t(msg>>8),
                         0, 0, 17});
    for (unsigned j = 0; j < 8; ++j) pb.push_back(uint8_t(ticks >> (8*j)));
    pb.insert(pb.end(), {26, uint8_t(payload.size())});
    pb.insert(pb.end(), payload.begin(), payload.end());
    uint8_t n = pb.size() + (large ? 4 : 2);
    Bytes q{4, 1, 0, uint8_t(large ? 0x22 : 0x21), 0, uint8_t(n+3), 0, 2, n, 0,
            uint8_t(pb.size()), 0};
    if (large) q.insert(q.end(), {0, 0});
    q.insert(q.end(), pb.begin(), pb.end());
    for (unsigned l = 0; l < q.size(); ++l) zorn_sns_receive(2, 7, q.data(), l);
    zorn_sns_receive(2, 8, q.data(), q.size());
    zorn_sns_receive(2, 7, q.data(), q.size());
}

int main()
{
    SnoState state;
    sno_init(&state);
    assert(sno_update(&state, -65536, 0, 0, 0) == -1);
    assert(sno_update(&state, -65536, 0, 0, 250) == SNO_LANDSCAPE_LEFT);
    assert(sno_update(&state, -45000, -46000, 0, 600) == -1);
    assert(sno_update(&state, 0, 0, -65536, 700) == -1);
    assert(sno_update(&state, 0, 0, -65536, 950) == SNO_FACE_UP);
    SnsFusion level{};
    int32_t portrait[] = {0, -65536, 0}, still[] = {0, 0, 0};
    uint8_t motion[60];
    sns_fusion_accel(&level, portrait);
    assert(sns_fusion_step(&level, still, 1, motion));
    float fields[10];
    memcpy(fields, motion+12, sizeof(fields));
    assert(std::abs(fields[0]-0.707107f) < 0.001 && std::abs(fields[3]-0.707107f) < 0.001);
    for (unsigned i = 7; i < 10; ++i) assert(std::abs(fields[i]) < 0.001);
    QcomQrtr router;
    qcom_qrtr_init(&router, 1, sendPacket, nullptr);
    zorn_sns_reset(&router);
    zorn_sns_server(2, 7, 1);
    zorn_sns_server(2, 7, 1);
    assert(requests == 6);
    indicate(0xab, 768, {10, 5, 'a', 'c', 'c', 'e', 'l'});
    assert(!zorn_sns_stats[1]);
    zorn_sns_retry();
    assert(requests == 12);
    uint8_t id = 0;
    for (auto name : {"accel", "gyro", "mag", "ambient_light", "proximity", "mag_cal"}) {
        Bytes lookup{10, uint8_t(strlen(name))};
        lookup.insert(lookup.end(), name, name + strlen(name));
        ++id;
        lookup.insert(lookup.end(), {18, 18, 9});
        lookup.insert(lookup.end(), 8, id);
        lookup.push_back(17);
        lookup.insert(lookup.end(), 8, id);
        indicate(0xab, 768, lookup);
        indicate(0xab, 768, lookup);
    }
    zorn_sns_retry();
    assert(requests == 17 && zorn_sns_stats[1] == 6 && zorn_sns_stats[0] == 3);
    indicate(1, 1025, {10, 12, 0,0,0,0, 0,0,0,0, 0x0a,0xe8,0x1c,0x41});
    indicate(2, 1025, {13,0,0,0,0, 13,0,0,0,0, 13,0,0,0x80,0xbf}, true);
    assert(reports[0] == 1 && reports[1] == 1 && zorn_sns_stats[0] == 4 && zorn_sns_stats[6] == 1000);
    indicate(5, 769, {8, 1});
    auto stream = [](uint8_t id, float x, float y, float z, uint64_t ticks) {
        float data[] = {x, y, z};
        Bytes b{10, 12};
        auto *p = reinterpret_cast<uint8_t *>(data);
        b.insert(b.end(), p, p + sizeof(data));
        indicate(id, 1025, b, false, ticks);
    };
    assert(!reports[SNS_COMPASS] && !reports[SNS_MOTION9]);
    for (unsigned j = 1; j <= 20; ++j) {
        uint64_t t = j * 384000;
        stream(3, -25, 1, -35, t);
        stream(1, 0.020f, 8.375f, 4.835f, t);
        stream(2, 0, 0, 0, t);
        if (j <= 13) assert(!reports[SNS_HID_ORIENT]);
    }
    assert(reports[SNS_PROX] == 1 && reports[SNS_MAG] == 20);
    assert(reports[SNS_COMPASS] && reports[SNS_FUSION6] == 21);
    assert(zorn_sns_stats[7] == 1 && zorn_sns_stats[8] == 21);
    // SEE specific force before the iOS gravity sign conversion.
    struct Pose { float x, y; unsigned code; };
    const Pose poses[] = {{-1, 0, 4}, {0, -1, 2}, {1, 0, 3}, {0, 1, 1}};
    uint64_t tick = 20 * 384000;
    for (auto pose : poses) {
        expectedPose = pose.code;
        unsigned before = reports[SNS_HID_ORIENT];
        for (int j = 0; j < 15; ++j)
            stream(1, pose.x*9.80665f, pose.y*9.80665f, 0, tick += 384000);
        assert(reports[SNS_HID_ORIENT] == before + 1);
    }
    assert(axes[SNS_MAG][0] == -250000 && axes[SNS_MAG][1] == 10000);
    stream(2, 1, -2, 0, tick);
    assert(axes[SNS_GYRO][0] == 10000 && axes[SNS_GYRO][1] == -20000);
    assert(reports[SNS_MOTION9] == reports[SNS_COMPASS]);
    assert(sns_hid_kind(SNS_MAG)->page == 0xff00 && sns_hid_kind(SNS_MAG)->usage == 10);
    for (unsigned k : {SNS_COMPASS, SNS_MOTION9}) {
        assert(SNS_MASK & (1u << k));
        assert(sns_hid_kind(k)->page == 0xff0c);
        assert(sns_hid_kind(k)->usage == (k == SNS_COMPASS ? 8 : 4));
    }
    // Settle face up, then yaw clockwise by 90 degrees over two seconds.
    expectedPose = 5;
    float start = 0;
    for (int j = -150; j <= 100; ++j) {
        tick += 384000;
        float angle = j > 0 ? j*0.015707963f : 0;
        stream(3, -25*std::cos(angle), -25*std::sin(angle), -35, tick);
        stream(2, 0, 0, j > 0 ? -0.78539816f : 0, tick);
        stream(1, 0, 0, 9.80665f, tick);
        if (j == 0) start = lastHeading;
    }
    float turn = std::remainder(lastHeading - start, 360.0f);
    assert(turn > 70 && turn < 110);
    // Late SEE calibration after gyro-only startup. Bias and field are both in uT.
    Bytes cal{10, 12};
    float bias[] = {80, -60, 15};
    auto *bytes = reinterpret_cast<uint8_t *>(bias);
    cal.insert(cal.end(), bytes, bytes + sizeof(bias));
    cal.insert(cal.end(), {32, 3});
    indicate(3, 1022, cal); // wrong SUID
    indicate(6, 1022, {10, 4, 0, 0, 0, 0, 32, 3});
    stream(3, 80, -35, -20, tick += 384000);
    assert(axes[SNS_MAG][0] == 800000);
    indicate(6, 1022, cal);
    for (int j = -50; j <= 400; ++j) {
        tick += 384000;
        float angle = j > 0 ? j*0.015707963f : 0;
        stream(3, 80-25*std::sin(angle), -60+25*std::cos(angle), -20, tick);
        stream(2, 0, 0, j > 0 ? -0.78539816f : 0, tick);
        stream(1, 0, 0, 9.80665f, tick);
        if (!j) {
            assert(axes[SNS_MAG][0] == 0 && axes[SNS_MAG][1] == 250000);
            assert(axes[SNS_MAG][2] == -350000);
        }
        if (j >= 0) assert(std::abs(std::remainder(lastHeading - j*0.9f, 360.0f)) < 3);
    }
    // Independent cold starts, without gyro integration. Face up: atan2(-Mx, My).
    for (int degrees : {0, 90, 180, 237, 270}) {
        SnsCompass c;
        sns_compass_init(&c);
        const int32_t gravity[] = {0, 0, -65536};
        const int32_t offset[] = {80*65536, -60*65536, 15*65536};
        double rad = degrees * 0.017453292519943295;
        const int32_t field[] = {offset[0] - int32_t(25*65536*std::sin(rad)),
                                 offset[1] + int32_t(25*65536*std::cos(rad)), -20*65536};
        sns_compass_set_accel(&c, gravity);
        sns_compass_set_mag_cal(&c, offset, 3);
        sns_compass_set_mag(&c, field, 3);
        uint8_t report[SNS_COMPASS_REPORT_BYTES];
        int32_t heading;
        assert(!sns_compass_build_report(&c, report, &heading));
        assert(std::abs(std::remainder(heading/1000.0 - degrees, 360.0)) < 0.1);
    }
    char xml[16384];
    assert(sns_hid_personalities(SNS_MASK, xml, sizeof(xml)));
    for (unsigned i = 0; i < SNS_HID_KINDS; ++i) {
        if (!(SNS_MASK & (1u << i))) continue;
        uint32_t len;
        assert(strstr(xml, sns_hid_kind(i)->product));
        assert(sns_hid_descriptor(i, &len) && len > 10);
    }
    zorn_sns_server(2, 7, 0);
    assert(zorn_sns_stats[0] == 1 && !zorn_sns_stats[1]);
}
