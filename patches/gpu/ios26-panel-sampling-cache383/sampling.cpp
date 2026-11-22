#include "ZornPanelSampling383.h"
#include <cassert>
#include <cstdio>
#include <vector>

namespace P = ZornPanelSampling383;

static int64_t reference(int64_t i, int64_t n, int64_t out)
{
    const __int128 raw = ((__int128(2) * i + 1) * n - out) * 128 / out;
    return raw < 0 ? 0 : raw > (n - 1) * 256 ? (n - 1) * 256 : int64_t(raw);
}

static void check(P::Axis axis)
{
    P::Cache columns, rows;
    std::vector<uint32_t> index(axis.visibleEnd, UINT32_MAX);
    std::vector<uint16_t> weight(axis.visibleEnd, UINT16_MAX);
    std::vector<int64_t> offset(axis.visibleEnd, -1);
    assert(P::columns(columns, axis, index.data(), weight.data()));
    assert(P::rows(rows, axis, offset.data()));
    for (int p = 0; p < axis.visibleFirst; ++p)
        assert(index[p] == UINT32_MAX && weight[p] == UINT16_MAX && offset[p] == -1);
    for (int p = axis.visibleFirst; p < axis.visibleEnd; ++p) {
        const int64_t i = int64_t(p) - axis.first;
        const int64_t out = int64_t(axis.end) - axis.first;
        if (axis.filtered) {
            const int64_t at = reference(i, axis.samples, out);
            assert(offset[p] == at && index[p] == (at >> 8));
            assert(weight[p] == (index[p] + 1 < uint32_t(axis.samples) ? at & 255 : 0));
        } else {
            const int64_t at = axis.sourceOrigin + i * axis.samples / out;
            assert(index[p] == at && offset[p] == at && weight[p] == UINT16_MAX);
        }
    }
    assert(!P::columns(columns, axis, index.data(), weight.data()));
    assert(!P::rows(rows, axis, offset.data()));
}

int main()
{
    check({0, 1440, 0, 1440, 1125, 0, true});
    check({0, 3200, 0, 3200, 2436, 0, true});
    check({-71, 721, 11, 712, 1680, 0, true});
    check({-29, 3221, 5, 3200, 2436, 53, false});
    check({71, 128, 96, 128, 1, 0, true});
    check({-(INT32_MAX - 16), 16, 1, 15, INT32_MAX, 0, true});

    const P::Axis horizontal{0, 1440, 0, 1440, 1125, 0, true};
    const P::Axis vertical{0, 3200, 0, 3200, 2436, 0, true};
    P::Cache columns, rows;
    unsigned updates = 0;
    const auto observe = [&](int32_t, int64_t) { ++updates; };
    assert(columns.update(horizontal, observe) && rows.update(vertical, observe));
    const unsigned cold = updates;
    assert(!columns.update(horizontal, observe) && !rows.update(vertical, observe));
    const unsigned warm = updates - cold;
    assert(cold == 4640 && warm == 0);

    auto changed = horizontal;
    changed.filtered = false;
    assert(columns.update(changed, observe));
    assert(!columns.update(changed, observe));
    ++changed.sourceOrigin;
    assert(columns.update(changed, observe));
    ++changed.visibleFirst;
    assert(columns.update(changed, observe));
    --changed.visibleEnd;
    assert(columns.update(changed, observe));
    --changed.first;
    assert(columns.update(changed, observe));
    ++changed.end;
    assert(columns.update(changed, observe));
    --changed.samples;
    assert(columns.update(changed, observe));
    assert(!rows.update(vertical, observe));
    std::printf("column_and_row_coordinates_cold=%u warm=%u\n", cold, warm);
}
