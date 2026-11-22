// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <cassert>
#include <cstdio>
#include "ZornEpssCap443.h"

namespace Epss = ZornEpssCap443;

struct Fake {
    uint32_t registers[Epss::DomainCount][Epss::WindowSize / 4]{};
    unsigned writes = 0;
    bool dropSecondWrite = false;

    Fake()
    {
        for (unsigned index = 0; index < Epss::DomainCount; ++index) {
            const auto &d = Epss::Domains[index];
            put(index, Epss::Enabled, 1);
            put(index, Epss::DcvsControl, index >= 2);
            put(index, Epss::DomainState, d.capL);
            for (unsigned row = 0; row <= d.rows; ++row)
                put(index, Epss::FrequencyLut + row * 4,
                    (1u << 30) | (d.cores << 16) | d.table[row < d.rows ? row : row - 1]);
            for (unsigned core = 0; core < d.cores; ++core)
                put(index, Epss::VoteRegister(core), d.rows - 1);
        }
    }

    void put(unsigned index, unsigned offset, uint32_t value) { registers[index][offset / 4] = value; }

    bool read(unsigned index, unsigned offset, uint32_t &out) const
    {
        assert(index < Epss::DomainCount && !(offset & 3) && offset < Epss::WindowSize);
        out = registers[index][offset / 4];
        return true;
    }

    bool write(unsigned index, unsigned offset, uint32_t value)
    {
        uint32_t previous = 0;
        read(index, offset, previous);
        assert(offset >= Epss::PerfRequest && offset <= Epss::VoteRegister(Epss::Domains[index].cores - 1));
        assert(value < previous && Epss::Domains[index].table[value] == Epss::Domains[index].capL);
        if (++writes != 2 || !dropSecondWrite) put(index, offset, value);
        return true;
    }
};

int main()
{
    using Epss::Status;
    uint64_t packed = 0;
    Epss::Plan plan{};
    Fake accepted;
    accepted.put(1, Epss::PerfRequest, 0);  // Preserve the already-lower request.
    assert(Epss::lower(accepted, plan, packed) == Status::Verified && accepted.writes == 5);
    assert(plan.votes[0] == 1 && plan.votes[1] == 1 && plan.votes[2] == 1 && plan.votes[3] == 3);
    assert(packed == 0x5f5f6565591a4646ull);
    uint32_t vote = 0;
    assert(accepted.read(1, Epss::PerfRequest, vote) && !vote);
    accepted.put(3, Epss::VoteRegister(2), Epss::Domains[3].rows-1);
    assert(!Epss::observe(accepted, plan, packed) && accepted.writes == 5);

    Fake wrongBoard;
    wrongBoard.put(3, Epss::FrequencyLut, (1u << 30) | 27);
    assert(Epss::lower(wrongBoard, plan, packed) == Status::Refused && !wrongBoard.writes);
    Fake boostCap;
    boostCap.put(0, Epss::FrequencyLut + 9 * 4, (1u << 30) | (1u << 16) | 70);
    assert(Epss::lower(boostCap, plan, packed) == Status::Refused && !boostCap.writes);
    Fake disabled;
    disabled.put(2, Epss::Enabled, 0);
    assert(Epss::lower(disabled, plan, packed) == Status::Refused && !disabled.writes);
    Fake unknownRequest;
    unknownRequest.put(2, Epss::PerfRequest, Epss::MaxRows);
    assert(Epss::lower(unknownRequest, plan, packed) == Status::Refused && !unknownRequest.writes);
    Fake stopped;
    stopped.dropSecondWrite = true;
    assert(Epss::lower(stopped, plan, packed) == Status::Uncertain && stopped.writes == 2);
    std::puts("PASS K80 factory tables, per-core downward requests, no-write refusal, and uncertain readback");
}
