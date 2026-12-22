// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "HoujiCmdDb.h"

namespace ZornMpss {
// pineapple.c, bcm-voter.c. LLCC -> EBI uses MC0 and ACV. The crypto
// path joins at LLCC. Active votes only, without the PERF_MODE tag.
enum BcmId : unsigned { Mc0, Acv, Ce0, Sn3, Sn0, Sh1, Sh0, Cn0 };
struct BcmVote { uint32_t address, word; unsigned vcd; BcmId id; uint32_t ipaWord = 0; };
struct IccPlan { BcmVote votes[8]; unsigned count, groups; };

enum class Path { Bus, Crypto, Shared };
inline int planIcc(HoujiCmdDb &db, Path path, IccPlan &out) {
    // IPA and crypto share the A2NOC -> SNOC -> LLCC -> EBI path.
    // The IPA configuration path adds CN0 and SH1 (enable masks).
    struct Node { const char *name; unsigned width, channels; };
    constexpr Node nodes[] = {{"MC0",4,4}, {"ACV",0,0}, {"CE0",8,1},
        {"SN3",16,1}, {"SN0",16,1}, {"SH1",0,0}, {"SH0",16,4}, {"CN0",0,0}};
    out = {};
    IccPlan plan = {};
    const unsigned count = path == Path::Bus ? 2 : path == Path::Crypto ? 7 : 8;
    for (unsigned i = 0; i < count; ++i) {
        const BcmId id = BcmId(i);
        const Node &node = nodes[id];
        QcomRpmhResource r = {};
        uint8_t aux[8];
        int rc = houji_cmd_lookup(&db, node.name, &r, aux);
        if (rc) return rc;
        for (unsigned j = 0; j < i; ++j)
            if (plan.votes[j].address == r.address) return QcomRpmhCorrupt;
        uint32_t word = 1; // ACV, SH1 and CN0 enable_mask
        uint32_t ipaWord = 1;
        if (node.width) {
            const uint32_t unit = houji_cmd_u32(aux);
            const uint16_t width = houji_cmd_u16(aux + 4);
            if (!unit || !width) return QcomRpmhCorrupt;
            auto vote = [&](uint32_t rate, unsigned channels) -> uint32_t {
                uint64_t scaled = uint64_t(rate) * width / (node.width * channels);
                scaled = scaled * 1000 / unit;
                return scaled > 0x3fff ? 0x3fff : (scaled ? uint32_t(scaled) : 1);
            };
            word = (vote(UINT32_MAX,node.channels) << 14) | vote(UINT32_MAX,1);
            ipaWord = (vote(600000,node.channels) << 14) | vote(1900000,1);
        }
        unsigned pos = i;
        while (pos && plan.votes[pos-1].vcd > aux[6]) {
            plan.votes[pos] = plan.votes[pos-1];
            --pos;
        }
        plan.votes[pos] = {r.address, word | (1u << 29), aux[6], id};
        if (path == Path::Shared && id != Ce0)
            plan.votes[pos].ipaWord = ipaWord | (1u << 29);
        ++plan.count;
    }
    unsigned batch = 0;
    for (unsigned i = 0; i < plan.count; ++i) {
        if (++batch > 4) return QcomRpmhArgument; // do not split a VCD across TCS requests
        if (i + 1 == plan.count || plan.votes[i].vcd != plan.votes[i+1].vcd) {
            plan.votes[i].word |= 1u << 30;
            ++plan.groups;
            batch = 0;
        }
    }
    out = plan;
    return 0;
}

// Linux IPA v5.5 core rate. clk-rpmh.c stores IP0 units in kHz,
// with a 14-bit peak vote. Do not silently clamp an inexact rate.
struct IpaPower {
    IccPlan fabric;
    uint32_t address, unitKhz, enable, disable;
    unsigned vcd;
};
inline int planIpaPower(HoujiCmdDb &db, IpaPower &out) {
    out = {};
    IpaPower plan = {};
    int rc = planIcc(db,Path::Shared,plan.fabric);
    if (rc) return rc;
    QcomRpmhResource ip = {};
    uint8_t aux[8] = {};
    rc = houji_cmd_lookup(&db,"IP0",&ip,aux);
    if (rc) return rc;
    for (unsigned i = 0; i < plan.fabric.count; ++i)
        if (ip.address == plan.fabric.votes[i].address) return QcomRpmhCorrupt;
    constexpr unsigned rateKhz = 120000;
    const auto unit = houji_cmd_u32(aux);
    if (!unit || rateKhz % unit || rateKhz / unit > 0x3fff) return QcomRpmhNoLevel;
    plan.address = ip.address;
    plan.unitKhz = unit;
    plan.vcd = aux[6];
    plan.enable = (1u << 30) | (1u << 29) | (rateKhz / unit);
    plan.disable = 1u << 30;
    out = plan;
    return 0;
}

// All access is serialized by the APPS TCS2 owner. Store raw, acknowledged
// CPU requests so a handover restores the latest request, not the boot one.
enum class Bandwidth { Off, Bus, Crypto, Ipa };
struct DdrState {
    uint32_t address[3], word[3]; // SH0, MC0, ACV
    Bandwidth mode;
};
inline int cpuIndex(BcmId id) {
    return id == Sh0 ? 0 : id == Mc0 ? 1 : id == Acv ? 2 : -1;
}
inline bool matches(const IccPlan &plan, const DdrState &cpu) {
    if (plan.count != 7 && plan.count != 8) return false;
    unsigned found = 0, batch = 0;
    for (unsigned i = 0; i < plan.count; ++i) {
        const auto &v = plan.votes[i];
        if (++batch > 4 || ((plan.count == 8 && v.id != Ce0) != bool(v.ipaWord))) return false;
        if (v.word & (1u << 30)) batch = 0;
        int j = cpuIndex(v.id);
        if (j < 0) continue;
        if (!v.address || v.address != cpu.address[j]) return false;
        found |= 1u << j;
    }
    return found == 7 && batch == 0;
}
// Average bandwidth adds (saturating), peak takes the maximum.
// Enable masks are bit sets. Commit bits belong to the submitting batch.
inline uint32_t aggregate(BcmId id, uint32_t a, uint32_t b) {
    constexpr uint32_t valid = 1u << 29, mask = 0x3fff;
    if (!(b & valid)) return a;
    if (!(a & valid)) return b;
    if (id == Acv || id == Sh1 || id == Cn0) return valid | ((a | b) & mask);
    const uint32_t x = ((a >> 14) & mask) + ((b >> 14) & mask);
    const uint32_t y = (a & mask) > (b & mask) ? a & mask : b & mask;
    return valid | ((x > mask ? mask : x) << 14) | y;
}

inline uint32_t combined(const BcmVote &v, Bandwidth mode, uint32_t cpu) {
    constexpr uint32_t commit = 1u << 30, valid = 1u << 29;
    const bool pil = (mode == Bandwidth::Crypto && v.id != Cn0) ||
                     (mode == Bandwidth::Bus && (v.id == Mc0 || v.id == Acv));
    uint32_t word = cpu;
    if (pil) word = aggregate(v.id, word, v.word);
    if (mode != Bandwidth::Off) word = aggregate(v.id, word, v.ipaWord);
    if (!(word & valid)) {
        if (v.id == Sn0) word = valid | (1u << 14) | 1u;
        if (v.id == Cn0) word = valid | 1u;
    }
    return (word & ~commit) | (v.word & commit);
}

template<class Submit>
int clockTransition(const IpaPower &power, Bandwidth mode, bool enable,
                    bool &held, bool &uncertain, Submit submit) {
    if (uncertain || !power.address || power.fabric.count != 8 || mode == Bandwidth::Off) return -16;
    if (held == enable) return 0;
    const uint32_t data = enable ? power.enable : power.disable;
    const int rc = submit(&power.address,&data,1);
    if (!rc) held = enable;
    if (rc == -60) uncertain = true;
    return rc;
}

// The caller holds TCS2 throughout. An incomplete multi-VCD transaction
// cannot be represented by a single mode. Quarantine it until system reset.
template<class Submit>
int transition(const IccPlan &plan, DdrState &cpu, Bandwidth next,
               bool &uncertain, Submit submit) {
    if (uncertain || !matches(plan, cpu)) return -16;
    if (next == Bandwidth::Ipa && plan.count != 8) return -22;
    if (cpu.mode == next) return 0;
    uint32_t addr[4], words[4];
    unsigned n = 0, completed = 0;
    for (unsigned i = 0; i < plan.count; ++i) {
        const auto &v = plan.votes[i];
        const int index = cpuIndex(v.id);
        addr[n] = v.address;
        words[n++] = combined(v, next, index < 0 ? 0 : cpu.word[index]);
        if (!(v.word & (1u << 30))) continue;
        int rc = submit(addr, words, n);
        if (rc) {
            uncertain = completed != 0 || rc == -60;
            return rc;
        }
        ++completed;
        n = 0;
    }
    cpu.mode = next;
    return 0;
}
}
