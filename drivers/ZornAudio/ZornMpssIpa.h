// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

namespace ZornMpss {
// sm8650.dtsi and ipa_smp2p_notify(): inbound bit 0 is a clock query,
// bit 1 is a separate setup interrupt. Publish enabled before valid.
// Do not claim the clock is off when another client might be voting.
template <typename Publish>
inline bool answerIpaClock(uint32_t request, uint32_t outbound, bool held,
                           bool fabric, bool uncertain, Publish publish) {
    if (!(request & 1) || (outbound & 1) || !held || !fabric || uncertain) return false;
    if (!(outbound & 2) && !publish(2u)) return false;
    return publish(1u);
}

// K80 data/ipa.dtsi ipa-base + ipa-cfg-offset, AP EE 0.
// Linux reg/ipa_reg-v5.5.c, ipa_endpoint_config(), ipa_mem_config().
constexpr uint64_t ipaConfig = 0x03e00000ULL + 0x140000;
constexpr uint32_t ipaFlavor = 0, ipaSharedSize = 0x5c;
// SM8650 dataipa IPA_5_5, ordinary WAN pipes. The modem owns the
// status destination. Only reference its ID, never program its registers.
constexpr unsigned modemWanConsumer = 22, apWanConsumer = 24;
struct IpaCaps {
    unsigned tx, rxBase, rx, offset, bytes;
    bool hasTx(unsigned pipe) const { return pipe < tx; }
    bool hasRx(unsigned pipe) const { return pipe >= rxBase && pipe - rxBase < rx; }
    // Only a compatibility check against the required endpoints. No
    // channel assignment can be inferred from FLAVOR_0 alone.
    bool fitsReference() const {
        return hasTx(2) && hasTx(12) && hasTx(14) && hasTx(15) &&
               hasRx(16) && hasRx(modemWanConsumer) && hasRx(apWanConsumer) && bytes >= 0x4fe8;
    }
};
inline bool ipaCapabilities(uint32_t flavor, uint32_t size, IpaCaps &out) {
    out = {};
    if (!size || size == UINT32_MAX || !flavor || flavor == UINT32_MAX) return false;
    IpaCaps caps = {(flavor >> 8) & 255u, flavor >> 24, (flavor >> 16) & 255u,
                    (size >> 16) * 8u, (size & 0xffff) * 8u};
    if (!caps.bytes || !caps.tx || !caps.rx || caps.tx > caps.rxBase ||
        caps.rxBase + caps.rx > 256) return false;
    out = caps;
    return true;
}
}

namespace ZornMpss {
// SM8650 data/ipa.dtsi, gsi_reg-v5.0.c (IPA 5.5, AP EE 0).
// The three offsets are in one 16 KiB CPU mapping.
constexpr uint64_t gsiApPage = 0x03e04000ULL + 0x24000;
constexpr unsigned gsiStatus = 0x1000, gsiHwParam2 = 0x1040, gsiHwParam4 = 0x1050;
struct GsiChannel {
    unsigned channel, pipe, entries, tlvs;
    bool tx;
};
// ipa_data-v5.5.c order: command, LAN, modem uplink and downlink.
// Each channel has an equally sized event ring, both use 16-byte elements.
constexpr GsiChannel gsiChannels[] = {
    {12,14,256,20,true}, {13,16,256,9,false},
    {11,2,512,25,true}, {1,apWanConsumer,256,9,false}
};
constexpr uint32_t gsiRingBase = 0x20000000;
constexpr unsigned gsiRingBytes = 0xa000;
struct GsiRingPair {
    uint32_t tre, event, bytes;
};
struct GsiPlan {
    unsigned channels, events;
    GsiRingPair rings[4];
    uint32_t next;
};
// Plan from a free contiguous slice of the AP IOVA pool. Do not infer
// ownership or program doorbells until the channel state is verified.
template<typename Read>
inline bool planGsi(bool authenticated, const IpaCaps &caps, uint32_t start,
                    uint32_t limit, Read read, GsiPlan &out) {
    out = {};
    if (!authenticated || !caps.fitsReference() || start < 0x20000000 ||
        start >= limit || limit > 0x40000000 || (start & 4095)) return false;
    const auto status = read(gsiStatus);
    if (status != 1) return false;
    const auto hw2 = read(gsiHwParam2), hw4 = read(gsiHwParam4);
    GsiPlan plan = {};
    plan.channels = hw2 & 255;
    plan.events = hw4 & 255;
    if (hw2 == UINT32_MAX || hw4 == UINT32_MAX || plan.events < 4 ||
        plan.events > 32 || plan.channels > 32) return false;
    unsigned i = 0;
    for (const auto &c : gsiChannels) {
        if (c.channel >= plan.channels ||
            !(c.tx ? caps.hasTx(c.pipe) : caps.hasRx(c.pipe))) return false;
        const unsigned bytes = c.entries * 16;
        const unsigned first = (start + bytes - 1) & ~(bytes - 1);
        if (first >= limit || 2*bytes > limit-first) return false;
        plan.rings[i++] = {first,first+bytes,bytes};
        start = first + 2*bytes;
    }
    plan.next = start;
    out = plan;
    return true;
}
}
