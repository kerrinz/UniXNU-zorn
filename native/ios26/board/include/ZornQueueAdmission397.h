// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include <stdint.h>
#include <string.h>
#include "ZornScanoutTrace348.h"

namespace ZornQueueAdmission397 {
constexpr uint32_t ExtraSlot = 1u << 31;
constexpr unsigned MaxFrames = ZornScanoutTrace348::MaxFlips;
constexpr unsigned HeaderWords = 2;
constexpr unsigned MaxWords = HeaderWords + MaxFrames * 2;
constexpr unsigned PrefixBytes = sizeof(",qa397=") - 1;
constexpr unsigned MaxBytes = PrefixBytes + 4 * ((MaxWords * sizeof(uint32_t) + 2) / 3);

inline uint32_t stamp(uint64_t at, bool extra)
{
    return at && at < ExtraSlot ? uint32_t(at) | (extra ? ExtraSlot : 0u) : 0u;
}

struct Trace {
    uint32_t startUs = 0;
    uint32_t count = 0;
    struct Frame { uint32_t requested, admitted; } frames[MaxFrames]{};

    void note(unsigned index, uint64_t requested, uint32_t admitted)
    {
        if (index != count || index >= MaxFrames) return;
        const uint32_t at = admitted & ~ExtraSlot;
        if (requested && requested <= at) frames[index] = {uint32_t(requested), admitted};
        ++count;
    }
};

template<class Encode>
unsigned format(char (&out)[MaxBytes + 1], const Trace &trace, Encode encode)
{
    if (!trace.startUs || !trace.count || trace.count > MaxFrames) return 0;
    uint8_t bytes[MaxWords * sizeof(uint32_t)];
    unsigned used = 0;
    auto put = [&](uint32_t word) {
        for (unsigned i = 0; i < sizeof(word); ++i) bytes[used++] = uint8_t(word >> (i * 8));
    };
    put(trace.startUs);
    put(trace.count);
    for (unsigned i = 0; i < trace.count; ++i) {
        put(trace.frames[i].requested);
        put(trace.frames[i].admitted);
    }
    memcpy(out, ",qa397=", PrefixBytes);
    encode(out + PrefixBytes, bytes, used);
    return PrefixBytes + 4 * ((used + 2) / 3);
}

inline unsigned append(char *line, unsigned cap, unsigned size, const char *value, unsigned bytes)
{
    if (!bytes || size < 2 || size >= cap || bytes >= cap - size) return size;
    memcpy(line + size - 2, value, bytes);
    size += bytes;
    memcpy(line + size - 2, "\r\n", 3);
    return size;
}
}
