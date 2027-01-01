/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Copyright (c) 2026, UniXNU contributors. All rights reserved. */
/* What iOS reads per sensor: see SensorsHid.h. */
#include "SensorsHid.h"

static const SnsHidKind kKinds[SNS_HID_KINDS] = {
    {0xff00, 0x03, "K80 Accelerometer", 0},
    {0xff00, 0x09, "K80 Gyroscope", 0},
    {0xff00, 0x0a, "K80 Compass", 0},
    {0xff00, 0x04, "K80 Ambient Light", 0},
    {0xff00, 0x08, "K80 Proximity", 1},   /* backboardd ignores a proximity service whose Placement is not 1 (top) */
    {0x0020, 0x31, "K80 Pressure", 0},
    {0x0020, 0x8a, "K80 Orientation", 0},
    {0xff0c, 0x08, "K80 Device Motion", 0},
    {0xff0c, 0x05, "K80 Fusion6", 0},
    {0xff0c, 0x04, "K80 Motion9", 0},
};

const SnsHidKind *sns_hid_kind(unsigned kind)
{
    return kind < SNS_HID_KINDS ? &kKinds[kind] : 0;
}

/* Feature report 2: report interval and report latency (us); IOHIDEventDriver writes iOS's demand there (r394). */
#define INTERVAL \
    0x85, 0x02, 0x05, 0x20, 0x0a, 0x0e, 0x03, 0x0a, 0x1b, 0x03, 0x15, 0x00, 0x27, 0xff, 0xff, 0xff, 0x7f, 0x55, 0x00, 0x75, 0x20, \
    0x95, 0x02, 0xb1, 0x02
#define AXES(page_usage, x) \
    0x06, 0x00, 0xff, 0x09, page_usage, 0xa1, 0x01, INTERVAL, 0x85, 0x01, 0x05, 0x20, \
    0x0a, (x) & 0xff, (x) >> 8, 0x0a, ((x) + 1) & 0xff, ((x) + 1) >> 8, 0x0a, ((x) + 2) & 0xff, ((x) + 2) >> 8, \
    0x17, 0x00, 0x00, 0x00, 0x80, 0x27, 0xff, 0xff, 0xff, 0x7f, 0x55, 0x0c, 0x75, 0x20, 0x95, 0x03, 0x81, 0x02, 0xc0
static const uint8_t kAccel[] = {AXES(0x03, 0x0453)};
static const uint8_t kGyro[] = {AXES(0x09, 0x0457)};
static const uint8_t kMag[] = {AXES(0x0a, 0x0485)};
static const uint8_t kProx[] = {0x06, 0x00, 0xff, 0x09, 0x08, 0xa1, 0x01, 0x85, 0x01, 0x05, 0x0c, 0x0a, 0x09, 0x01,
                                0x15, 0x00, 0x26, 0xff, 0x00, 0x75, 0x08, 0x95, 0x01, 0x81, 0x02, 0xc0};

/* Orientation: one bit per state on vendor usages 0xff0c/0x64..0x6a; IOHIDEventDriver turns a bit going 0 -> 1 into an orientation event. */
static const uint8_t kOrientation[] = {0x05, 0x20, 0x09, 0x8a, 0xa1, 0x01, 0x85, 0x01, 0x06, 0x0c, 0xff, 0x19, 0x64, 0x29, 0x6a, 0x15, 0x00,
                                  0x25, 0x01, 0x75, 0x01, 0x95, 0x07, 0x81, 0x02, 0x75, 0x01, 0x95, 0x01, 0x81, 0x03,
                                  /* r396: vendor message 0xff15/2, the sample's 8-byte timestamp. IOHIDEventDriver attaches it to the event as a
                                   * child; CoreMotion reads 0 without it and drops every orientation as stale. */
                                  0x06, 0x00, 0xff, 0x09, 0x23, 0xa1, 0x00, 0x15, 0x00, 0x26, 0xff, 0x00, 0x06, 0x15, 0xff, 0x09, 0x02,
                                  0x95, 0x08, 0x75, 0x08, 0x81, 0x02, 0xc0, 0xc0};

static const uint8_t kLight[] = {0x06, 0, 0xff, 9, 4, 0xa1, 1, INTERVAL, 0xc0};
static const uint8_t kPressure[] = {5, 0x20, 9, 0x31, 0xa1, 1, INTERVAL, 0xc0};
/* IOHIDEventDriver takes the data element under the Apple vendor message
 * physical collection and dispatches its bytes without the report ID. */
#define MOTION(usage, bytes) \
    0x06, 0x0c, 0xff, 0x09, usage, 0xa1, 1, INTERVAL, \
    0x06, 0, 0xff, 0x09, 0x23, 0xa1, 0, 0x85, 1, 0x06, 0x0c, 0xff, 0x09, usage, \
    0x15, 0, 0x26, 0xff, 0, 0x75, 8, 0x95, bytes, 0x81, 2, 0xc0, 0xc0
static const uint8_t kDevMotion[] = {MOTION(8, 108)};
static const uint8_t kFusion[] = {MOTION(5, 60)};
static const uint8_t kMotion9[] = {MOTION(4, 108)};
#undef MOTION
#undef AXES
#undef INTERVAL

const uint8_t *sns_hid_descriptor(unsigned kind, uint32_t *length)
{
    static const uint8_t *const tables[SNS_HID_KINDS] = {kAccel, kGyro, kMag, kLight, kProx, kPressure, kOrientation, kDevMotion, kFusion, kMotion9};
    static const uint32_t sizes[SNS_HID_KINDS] = {sizeof kAccel, sizeof kGyro, sizeof kMag, sizeof kLight, sizeof kProx, sizeof kPressure,
                                                  sizeof kOrientation, sizeof kDevMotion, sizeof kFusion, sizeof kMotion9};
    if (kind >= SNS_HID_KINDS) {
        if (length) *length = 0;
        return 0;
    }
    if (length) *length = sizes[kind];
    return tables[kind];
}

/* ---- the personalities, as XML text ---- */
typedef struct {
    char *out;
    uint32_t cap, len;
    int overflow;
} Xml;

static void put(Xml *x, const char *s)
{
    for (uint32_t i = 0; s[i]; ++i) {
        if (x->len + 1 >= x->cap) {x->overflow = 1; return;}
        x->out[x->len++] = s[i];
    }
}
static void put_uint(Xml *x, uint32_t v)
{
    char digits[11];
    unsigned n = 0;
    do {
        digits[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    char text[12];
    for (unsigned i = 0; i < n; ++i) text[i] = digits[n - 1 - i];
    text[n] = 0;
    put(x, text);
}
static void key_int(Xml *x, const char *key, uint32_t value)
{
    put(x, "<key>");
    put(x, key);
    put(x, "</key><integer>");
    put_uint(x, value);
    put(x, "</integer>");
}

uint32_t sns_hid_personalities(uint32_t mask, char *out, uint32_t capacity)
{
    Xml x = {out, capacity, 0, 0};
    if (!out || !capacity) return 0;
    put(&x, "<array>");
    for (unsigned kind = 0; kind < SNS_HID_KINDS; ++kind) {
        if (!(mask & (1u << kind))) continue;
        const SnsHidKind *k = &kKinds[kind];
        put(&x, "<dict><key>IOClass</key><string>IOHIDEventDriver</string>"
                "<key>IOProviderClass</key><string>IOHIDInterface</string>"
                /* no HIDDefaultBehavior: IOHIDFamily refuses the personality unless the device has that property too */
                "<key>CFBundleIdentifier</key><string>com.apple.iokit.IOHIDFamily</string>");
        key_int(&x, "IOProbeScore", 6000);   /* before any generic event driver personality of the same usage */
        put(&x, "<key>IOPropertyMatch</key><dict><key>Product</key><string>");
        put(&x, k->product);
        put(&x, "</string></dict><key>DeviceUsagePairs</key><array><dict>");
        key_int(&x, "DeviceUsagePage", k->page);
        key_int(&x, "DeviceUsage", k->usage);
        put(&x, "</dict></array>");
        key_int(&x, "PrimaryUsagePage", k->page);
        key_int(&x, "PrimaryUsage", k->usage);
        put(&x, "<key>Built-In</key><true/>");
        if (k->page == 0xff0c) {
            put(&x, "<key>PrimaryVendorEvents</key><array><integer>");
            put_uint(&x, ((uint32_t)k->page << 16) | k->usage);
            put(&x, "</integer></array>");
        }
        if (k->placement) key_int(&x, "Placement", k->placement);
        put(&x, "</dict>");
    }
    put(&x, "</array>");
    if (x.overflow) {
        out[0] = 0;
        return 0;
    }
    out[x.len] = 0;
    return x.len;
}

uint32_t sns_hid_orient_report(int state, uint8_t out[2])
{
    if (state < 0 || state > 6) return 0;
    out[0] = 1;
    out[1] = (uint8_t)(1u << state);
    return 2;
}
