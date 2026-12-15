// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornCpuRender26.h"
#include <cassert>
#include <initializer_list>

int main()
{
    constexpr uint32_t khz[] = {364800, 1747200, 1920000, 2265600};
    ZornCpuRender26 render;
    render.update(true, true, 799, 1000);
    assert(render.constrain(0, khz, 3) == 3);
    render.update(true, true, 820, 399);
    assert(!render.warm);
    render.update(true, true, 800, 400);
    assert(render.constrain(0, khz, 3) == 1);
    for (unsigned domain = 0; domain < 4; ++domain)
        for (unsigned vote = 0; vote < 4; ++vote)
            assert(render.constrain(domain, khz, vote) == (!domain && vote > 1 ? 1 : vote));
    render.update(true, true, 760, 250);
    assert(render.warm);
    render.update(true, true, 759, 400);
    assert(!render.warm);
    render.update(true, true, 810, 500);
    render.update(true, true, 810, 249);
    assert(!render.warm);
    render.update(true, true, 810, 500);
    render.update(true, false, 810, 500);
    assert(!render.warm);
    render.update(true, true, 810, 500);
    render.update(false, true, 810, 500);
    assert(!render.warm);

    constexpr uint32_t bins[] = {480000, 1804800, 1920000, 2035200, 2112000, 2553600};
    ZornCpuStartup26 boot;
    boot.update(true, 739, false, false);
    assert(boot.constrain(0, bins, 5) == 5);
    boot.update(true, 740, false, false);
    for (unsigned domain = 0; domain < 4; ++domain) {
        const unsigned max = domain ? 3u : 1u;
        for (unsigned vote = 0; vote < 6; ++vote)
            assert(boot.constrain(domain, bins, vote) == (vote < max ? vote : max));
    }
    boot.update(true, 700, false, false);
    assert(boot.warm);
    boot.update(true, 699, false, false);
    assert(!boot.warm);
    boot.update(false, 830, false, false);
    assert(!boot.warm);
    for (bool timeout : {false, true}) {
        auto capped = boot;
        capped.update(true, 800, false, false);
        assert(capped.warm);
        capped.update(true, 800, !timeout, timeout);
        assert(!capped.warm);
        capped.update(true, 880, false, false);
        assert(capped.finished && capped.constrain(2, bins, 5) == 5);
    }
}
