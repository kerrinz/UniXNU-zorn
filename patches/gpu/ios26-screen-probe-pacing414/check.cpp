#include <cassert>
#include <cstdio>
#include "ScreenProbePacing.h"

int main()
{
    using ScreenProbe::SubmitResult;
    ScreenProbe::Pacing _pacing;
    constexpr auto _runTag = 0x01234567u;
    constexpr uint64_t start = 52'000'000;
    for (unsigned i = 0; i < 204; ++i) {
        const auto tick = start + i * 49'000;
        _pacing.tick(tick);
        auto outcome = SubmitResult::Submitted;
        switch (i) {
        case 200: outcome = SubmitResult::Busy; break;
        case 201: outcome = SubmitResult::NoDrawable; break;
        case 202: outcome = SubmitResult::EncodeFailed; break;
        case 203: outcome = SubmitResult::Deadline; break;
        }
        if (outcome != SubmitResult::Busy)
            _pacing.drawable(tick, tick + (i == 201 ? 450 : 20));
        _pacing.result(outcome);
    }
    assert(_pacing.callbacks == 204 && _pacing.busy == 1 && _pacing.drawableCalls == 203);
    assert(_pacing.noDrawable == 1 && _pacing.encodeFailed == 1 && _pacing.deadline == 1);
    assert(_pacing.firstTickUs == start && _pacing.lastTickUs == 61'947'000 && _pacing.maxGapUs == 49'000);
    assert(_pacing.drawableTotalUs == 4490 && _pacing.drawableMaxUs == 450);
#include "emit.inc"
}
