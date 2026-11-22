// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornOpticalPresentMarkers486.h"
#define ZornOpticalPresentMarkers486 PreviousOptical
#include "PreviousOptical.h"
#undef ZornOpticalPresentMarkers486

#include <cassert>
#include <cstdio>
#include <memory>
#include <vector>

int main()
{
    namespace Optical = ZornOpticalPresentMarkers486;
    namespace Logical = ZornLogicalScanout480;
    auto before = std::make_unique<PreviousOptical::Overlay>();
    auto after = std::make_unique<Optical::Overlay>();
    std::vector<uint32_t> pristine(Logical::StridePixels * Logical::Height);
    for (size_t i = 0; i < pristine.size(); ++i)
        pristine[i] = uint32_t((i + (i >> 4)) * 2654435761u);
    auto priorPixels = pristine;
    auto newPixels = pristine;
    auto *priorBytes = reinterpret_cast<uint8_t *>(priorPixels.data());
    auto *newBytes = reinterpret_cast<uint8_t *>(newPixels.data());
    constexpr unsigned frameIds[] = {1, 57, 193, 1172, 1536};
    for (const auto frameId : frameIds) {
        const ZornScanoutSeconds482::Bin stats{uint8_t(frameId % 200), uint8_t(frameId % 100)};
        for (unsigned mode = 0; mode != 3; ++mode) {
            auto *rate = mode == 2 ? &stats : nullptr;
            before->draw(priorBytes, frameId, 0x25481, mode != 0, rate);
            after->draw(newBytes, frameId, 0x25481, mode != 0, rate);
            assert(priorPixels == newPixels);
            for (unsigned band = 0; band < Optical::Bands; ++band)
                for (unsigned y = Optical::Rows[band]; y < Optical::Rows[band] + Optical::Height; ++y)
                    for (unsigned x = Optical::X; x < Optical::X + Optical::Width; ++x)
                        assert(after->pristine(newPixels.data(), y, x) == pristine[y * Logical::StridePixels + x]);
            before->repaint(priorBytes);
            after->repaint(newBytes);
            assert(priorPixels == pristine && newPixels == pristine);
        }
    }
    std::puts("PASS v495 full-frame baseline equivalence, marker and HUD modes, pristine pixels and restoration");
}
