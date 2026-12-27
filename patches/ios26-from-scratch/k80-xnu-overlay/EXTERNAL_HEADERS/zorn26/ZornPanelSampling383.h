// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

#include <stdint.h>

namespace ZornPanelSampling383 {

struct Axis {
    int32_t first, end, visibleFirst, visibleEnd, samples, sourceOrigin;
    bool filtered;

    bool operator==(const Axis &other) const
    {
        return first == other.first && end == other.end &&
               visibleFirst == other.visibleFirst && visibleEnd == other.visibleEnd &&
               samples == other.samples && sourceOrigin == other.sourceOrigin &&
               filtered == other.filtered;
    }
};

// The arguments come from the accepted layer geometry. The centre formula
// keeps the established 8-bit fraction and rounding. The quotient/remainder
// form is needed only when scaling an unusually large source rectangle.
inline int64_t sampleAt(int64_t position, int64_t samples, int64_t length)
{
    const int64_t center = (2 * position + 1) * samples - length;
    if (center <= 0) return 0;
    const int64_t at = center <= INT64_MAX / 128 ? center * 128 / length :
        (center / length) * 128 + ((center % length) * 128) / length;
    const int64_t last = (samples - 1) * 256;
    return at > last ? last : at;
}

// A cache is owned by one framebuffer writer. Helpers only read the finished
// tables while they own the current row job.
class Cache {
public:
    template<class Store>
    bool update(const Axis &axis, Store store)
    {
        if (axis == previous_) return false;
        const int64_t length = int64_t(axis.end) - axis.first;
        for (int32_t p = axis.visibleFirst; p < axis.visibleEnd; ++p) {
            const int64_t i = int64_t(p) - axis.first;
            const int64_t at = axis.filtered ? sampleAt(i, axis.samples, length) :
                axis.sourceOrigin + i * axis.samples / length;
            store(p, at);
        }
        previous_ = axis;
        return true;
    }

private:
    Axis previous_{};
};

inline bool columns(Cache &cache, const Axis &axis, uint32_t *indices, uint16_t *weights)
{
    return cache.update(axis, [&](int32_t col, int64_t at) {
        if (axis.filtered) {
            indices[col] = uint32_t(at >> 8);
            weights[col] = uint16_t(indices[col] + 1 < uint32_t(axis.samples) ? at & 255 : 0);
        } else {
            indices[col] = uint32_t(at);
        }
    });
}

inline bool rows(Cache &cache, const Axis &axis, int64_t *offsets)
{
    return cache.update(axis, [&](int32_t row, int64_t at) { offsets[row] = at; });
}

} // namespace ZornPanelSampling383
