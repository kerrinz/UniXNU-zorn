// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornQseedScanout.h"
#include "inherited.inc"
#include "coefficient.inc"
#include <cassert>

int main()
{
    namespace Q = ZornQseedScanout;
    Q::Configuration baseline{}, selected{};
    assert(Q::build(inherited, ZORN_SCANOUT_BYTES, baseline));
    assert(buildQseedK80478(inherited, ZORN_SCANOUT_BYTES, selected));
    for (unsigned pipe = 0; pipe != 2; ++pipe) {
        for (unsigned reg = 0; reg != Q::PipeRegisters; ++reg) {
            const auto &old = baseline.pipes[pipe][reg];
            const auto &next = selected.pipes[pipe][reg];
            assert(old.offset == next.offset);
            if (reg != Q::PipeRegisters - 1) assert(next.value == old.value);
        }
        assert(selected.pipes[pipe][Q::PipeRegisters - 1].value == 0x20034401u);
    }
    uint32_t other[ZornVigMediaGeometry::Words];
    for (unsigned word = 0; word != ZornVigMediaGeometry::Words; ++word) other[word] = inherited[word];
    other[1 + ZornVigMediaGeometry::ScalerVersion] = 0x2004;
    assert(!buildQseedK80478(other, ZORN_SCANOUT_BYTES, selected));
}
