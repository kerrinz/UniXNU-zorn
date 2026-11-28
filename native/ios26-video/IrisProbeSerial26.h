/* SPDX-License-Identifier: GPL-2.0-only */
#pragma once
#include "IrisProbeReport26.h"

// Called only for text-producing callbacks; binary transfers and panic frames
// use their original producers. snprintf is supplied by IOKit or the host.
namespace IrisProbeSerial26 {
constexpr unsigned rowCapacity = 128;

inline unsigned row(char *out, unsigned cap, unsigned slot, const uint8_t (&identity)[16],
    const IrisProbeSnapshot26 &sample)
{
    constexpr char hex[] = "0123456789abcdef";
    char tag[33]{};
    for (unsigned i = 0; i < sizeof(identity); ++i) {
        tag[2*i] = hex[identity[i] >> 4];
        tag[2*i+1] = hex[identity[i] & 15];
    }
    int n;
    if (sample.returned) {
        n = snprintf(out, cap, "K80 IRIS26 %s %u %s returned %08x %d\r\n",
            tag, slot, sample.stage, sample.status, sample.source);
    } else {
        n = snprintf(out, cap, "K80 IRIS26 %s %u %s pending\r\n", tag, slot, sample.stage);
    }
    return n > 0 && unsigned(n) < cap ? unsigned(n) : 0;
}

inline unsigned append(char *out, unsigned bytes, unsigned cap, unsigned slot,
    const uint8_t (&tag)[16], const IrisProbeSnapshot26 &sample)
{
    if (!bytes || bytes >= cap || !out) return bytes;
    char text[rowCapacity];
    const unsigned count = row(text, sizeof(text), slot, tag, sample);
    if (count && count < cap - bytes) {
        memcpy(out + bytes, text, count + 1);
        return bytes + count;
    }
    return bytes;
}

struct Late {
    // Sole CDC producer. When cadence is pending, at most one intermediate
    // and one terminal packet may use otherwise idle transfer opportunities.
    bool sentPending = false, sentReturn = false;

    template<class Cadence>
    unsigned next(char *line, unsigned cap, unsigned slot, const uint8_t (&tag)[16], Cadence cadence)
    {
        if (cap <= rowCapacity) return cadence(line, cap, slot);
        const unsigned bytes = cadence(line, cap - rowCapacity, slot);
        const auto sample = zorn26_iris_probe_snapshot();
        if (bytes != UINT32_MAX) {
            const auto size = append(line, bytes, cap, slot, tag, sample);
            if (size > bytes && sample.returned) sentReturn = true;
            return size;
        }
        bool &sent = sample.returned ? sentReturn : sentPending;
        if (sent) return bytes;
        const unsigned size = row(line, cap, slot, tag, sample);
        if (!size) return bytes;
        sent = true;
        return size;
    }
};
}
