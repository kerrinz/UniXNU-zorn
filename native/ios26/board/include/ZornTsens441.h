// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include "HoujiThermalPolicy.h"

namespace ZornTsens441 {
struct Bank {
    uint32_t address, sensors;
    bool gpu;
};

// MiCode pineapple-thermal.dtsi CPU/CPUSS and GPUSS zones.
constexpr Bank Banks[] = {
    {0x0c228000u, 0x7ffeu, false},
    {0x0c229000u, 0x003eu, false},
    {0x0c22a000u, 0x01feu, true},
};
constexpr unsigned MappingBytes = 0x1ff;
constexpr unsigned Status(unsigned sensor) { return 0xa0 + sensor * 4; }
static_assert(Status(15) + sizeof(uint32_t) <= MappingBytes);
constexpr unsigned SamplePeriodMS = 250;
constexpr unsigned ReadBudgetUS = 20000;
// Software stop for these temporary trials. The vendor GPU passive trip is 95 C.
constexpr int StopDeciC = 1050;

struct Reading {
    unsigned count = 0;
    int hottest = 0;

    void note(int deciC)
    {
        if (!count || deciC > hottest) hottest = deciC;
        ++count;
    }

    bool hot() const { return count && hottest >= StopDeciC; }
};

struct Sample {
    Reading cpu{}, gpu{};

    bool hot() const { return cpu.hot() || gpu.hot(); }

    uint64_t pack(unsigned sequence) const
    {
        const auto temperature = [](const Reading &r) {
            return r.count ? uint64_t(r.hottest + 400) : 0;
        };
        return (uint64_t(sequence) << 32) |
            (uint64_t(gpu.count) << 27) | (uint64_t(cpu.count) << 22) |
            (temperature(gpu) << 11) | temperature(cpu);
    }
};

template<class Read, class Clock, class Pause>
Sample sample(Read read, Clock now, Pause pause)
{
    Sample out;
    const uint64_t deadline = now() + ReadBudgetUS;
    for (unsigned bank = 0; bank < sizeof(Banks) / sizeof(Banks[0]); ++bank) {
        auto &target = Banks[bank].gpu ? out.gpu : out.cpu;
        for (unsigned sensor = 0; sensor < 16; ++sensor) {
            if (!(Banks[bank].sensors & (1u << sensor))) continue;
            int deciC = 0;
            HoujiTsensSample raw{};
            if (houjiTsensRead([&] { return read(bank, Status(sensor)); }, now, pause,
                              deadline, &deciC, &raw))
                target.note(deciC);
        }
    }
    return out;
}
}
