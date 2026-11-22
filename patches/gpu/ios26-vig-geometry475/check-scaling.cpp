// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornQseedScanout.h"
#include "inherited.inc"
#include <cassert>

namespace V = ZornVigMediaGeometry;
namespace Q = ZornQseedScanout;

static uint32_t find(const Q::RegisterValue (&registers)[Q::PipeRegisters], uint32_t offset)
{
    for (const auto &reg : registers)
        if (reg.offset == offset) return reg.value;
    assert(false);
    return 0;
}

int main()
{
    constexpr auto bytes = uint64_t(Q::SourceHeight) * ZORN_SCANOUT_STRIDE;
    Q::Configuration result{};
    assert(!Q::build(inherited, bytes - 1, result));
    assert(Q::build(inherited, bytes, result));
    for (unsigned pipe = 0; pipe != 2; ++pipe) {
        const auto base = ZornDpuHandoff321::PipeOffsets[pipe];
        const auto scaler = base + V::Qseed;
        const auto &regs = result.pipes[pipe];
        for (unsigned index = 0; index != Q::PipeRegisters; ++index) {
            assert(regs[index].offset >= base && regs[index].offset < scaler + 0xe0);
            for (unsigned prior = 0; prior != index; ++prior)
                assert(regs[index].offset != regs[prior].offset);
        }
        const auto source = find(regs, base);
        const auto origin = find(regs, base + 8);
        const auto phase = find(regs, scaler + 0x90);
        const auto step = find(regs, scaler + 0x10);
        assert(source == (2436u << 16 | 563u));
        assert(origin == (pipe ? 562u : 0u));
        assert(phase == (pipe ? Q::PhaseOne / 2 : 0u));
        assert(step == 1638400u);
        assert(find(regs, scaler + 0x14) == (uint64_t(2436) * Q::PhaseOne) / 3200u);
        assert(find(regs, scaler + 0x20) == 0x02040204u);
        assert(regs[Q::PipeRegisters - 1].offset == scaler + 0x04);
        assert(regs[Q::PipeRegisters - 1].value == 0xa0034401u);
        for (unsigned x = 0; x < 720; ++x) {
            const uint64_t position = uint64_t(origin) * Q::PhaseOne + phase + uint64_t(x) * step;
            const uint64_t reference = uint64_t(pipe * 720 + x) * 1125 * Q::PhaseOne / 1440;
            const auto left = uint32_t(position / Q::PhaseOne);
            const auto right = left == 1124 ? left : left + 1;
            assert(position == reference && left >= origin && right < origin + (source & 0xffff));
        }
    }
    uint32_t changed[V::Words];
    for (unsigned i = 0; i != V::Words; ++i) changed[i] = inherited[i];
    changed[1 + V::PipeWords + V::DestinationOrigin] = 0;
    assert(!Q::build(changed, bytes, result));
    changed[1 + V::PipeWords + V::DestinationOrigin] = 720;
    changed[1 + V::Format] ^= 1 << 30;
    assert(!Q::build(changed, bytes, result));
}
