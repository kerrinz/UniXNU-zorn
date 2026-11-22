// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include <stdint.h>

namespace ZornEpssCap443 {
// MiCode pineapple.dtsi and qcom-cpufreq-hw.c, with the four frequency
// tables verified via K80 Recovery. Units are multiples of the 19.2 MHz XO.
constexpr uint8_t Little[] = {19,24,29,35,41,47,53,59,65,70,76,82,88,94,100,106,112,118};
constexpr uint8_t Gold[] = {26,32,38,44,50,56,62,67,73,78,84,89,95,100,106,111,
    114,117,121,124,127,131,134,137,141,144,148,151,154,157,160,164};
constexpr uint8_t Prime[] = {25,30,35,41,47,53,59,65,71,77,83,89,95,101,106,110,113,
    117,120,124,127,130,133,137,140,143,146,150,153,156,159,162,166,169,172};

struct Domain {
    uint32_t base;
    unsigned cores, rows, capL;
    const uint8_t *table;
};
constexpr Domain Domains[] = {
    {0x17d91000, 2, sizeof(Little), 70, Little},
    {0x17d92000, 2, 29, 89, Gold},
    {0x17d93000, 1, sizeof(Prime), 101, Prime},
    {0x17d94000, 3, sizeof(Gold), 95, Gold},
};
constexpr unsigned DomainCount = sizeof(Domains) / sizeof(Domains[0]);
constexpr unsigned WindowSize = 0x1000;
constexpr unsigned Enabled = 0x0, DomainState = 0x20, DcvsControl = 0xb0;
constexpr unsigned FrequencyLut = 0x100, PerfRequest = 0x320, MaxRows = 40;
constexpr unsigned FrequencyL(unsigned value) { return value & 0xffu; }
constexpr unsigned CoreCount(unsigned value) { return (value >> 16) & 7u; }
constexpr unsigned VoteRegister(unsigned core) { return PerfRequest + 4 * core; }

enum class Status : unsigned { Pending, Verified, Refused, Uncertain, RequestChanged };

struct Plan {
    unsigned votes[DomainCount]{}, limit[DomainCount]{};
    uint32_t original[DomainCount][3]{};
};

template<class Port>
bool voteCount(Port &port, unsigned index, unsigned &votes)
{
    uint32_t enabled = 0, mode = 0;
    if (!port.read(index, Enabled, enabled) || !(enabled & 1) ||
        !port.read(index, DcvsControl, mode)) return false;
    votes = mode & 1 ? Domains[index].cores : 1;
    return true;
}

template<class Port>
bool prepare(Port &port, Plan &plan)
{
    for (unsigned index = 0; index < DomainCount; ++index) {
        const auto &domain = Domains[index];
        if (!voteCount(port, index, plan.votes[index]) || domain.rows >= MaxRows) return false;
        unsigned coresAtFirstRow = 0;
        bool limitFound = false;
        for (unsigned row = 0; row <= domain.rows; ++row) {
            uint32_t raw = 0;
            if (!port.read(index, FrequencyLut + 4 * row, raw) || !(raw >> 30)) return false;
            if (row == 0) coresAtFirstRow = CoreCount(raw);
            const auto expected = domain.table[row < domain.rows ? row : row - 1];
            if (FrequencyL(raw) != expected) return false;
            if (expected == domain.capL && CoreCount(raw) == coresAtFirstRow) {
                plan.limit[index] = row;
                limitFound = true;
            }
        }
        if (!limitFound || plan.limit[index] >= domain.rows) return false;
        for (unsigned core = 0; core < plan.votes[index]; ++core) {
            auto &original = plan.original[index][core];
            if (!port.read(index, VoteRegister(core), original) || original >= domain.rows) return false;
        }
    }
    return true;
}

template<class Port>
bool observe(Port &port, const Plan &plan, uint64_t &packed)
{
    uint64_t result = 0;
    for (unsigned index = 0; index < DomainCount; ++index) {
        unsigned votes = 0, highestRequest = 0;
        uint32_t state = 0;
        if (!voteCount(port, index, votes) || votes != plan.votes[index] ||
            !port.read(index, DomainState, state)) return false;
        for (unsigned core = 0; core < votes; ++core) {
            uint32_t request = 0;
            if (!port.read(index, VoteRegister(core), request) || request > plan.limit[index]) return false;
            if (request > highestRequest) highestRequest = request;
        }
        result |= uint64_t(Domains[index].table[highestRequest] | (FrequencyL(state) << 8)) << (16 * index);
    }
    packed = result;
    return true;
}

template<class Port>
Status lower(Port &port, Plan &plan, uint64_t &packed)
{
    if (!prepare(port, plan)) return Status::Refused;
    bool attempted = false;
    for (unsigned index = 0; index < DomainCount; ++index) {
        unsigned votes = 0;
        if (!voteCount(port, index, votes) || votes != plan.votes[index])
            return attempted ? Status::Uncertain : Status::Refused;
        for (unsigned core = 0; core < votes; ++core) {
            auto expected = plan.original[index][core];
            const auto reg = VoteRegister(core);
            uint32_t actual = 0;
            if (!port.read(index, reg, actual) || actual != expected)
                return attempted ? Status::Uncertain : Status::Refused;
            if (actual <= plan.limit[index]) continue;
            attempted = true;
            if (!port.write(index, reg, plan.limit[index]) ||
                !port.read(index, reg, actual) || actual != plan.limit[index]) return Status::Uncertain;
        }
    }
    return observe(port, plan, packed) ? Status::Verified :
        (attempted ? Status::Uncertain : Status::Refused);
}
}
