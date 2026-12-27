/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_CLOCK_VDD_UNPREPARE_H
#define ZORN_GEN7_CLOCK_VDD_UNPREPARE_H
#include "ZornGen7ClockVddPrepare.h"
namespace ZornGen7Clock {class NativeCcfUnprepare;}
namespace ZornGen7Rpmh {
enum class VddUnprepareAssessment : uint32_t {InputUnavailable,NativeClassUnavailable,LowerErrorRetained,SourceVoidReturned};
struct VddUnprepareResult {VddUnprepareAssessment assessment;bool source_void_returned;VddClassResult last_class;};
/* Actual clk_unprepare_regmap:observed NULL rate_max is source void no-op;
 * otherwise real recorded VDD level removes votes in class/primary order via
 * fresh concrete native class/core/ARC/RSC operations. No rate/level fix-up or
 * supplied voltage/provider success. Source ignores unvote error in void
 * wrapper;approved first-error/unknown retention stops,keeps raw last_class and
 * partial counts/resources without claiming wrapper errno0/parent release.
 * All actual source global-VDD/prepare/dependency lock identities/lifetimes
 * remain mandatory. One fresh operation per actual occurrence,not cached
 * success replay. No native/API/VDD/unvote/free/clock/model/device execution.
 */
class ClockVddUnprepare final {
public:
    explicit ClockVddUnprepare(const ActualClockVddFields &);VddUnprepareResult unprepareActual();
private:
    friend class ZornGen7Clock::NativeCcfUnprepare;
    const ActualClockVddFields fields_;bool attempted_=false;VddUnprepareResult result_{};
    VddUnprepareResult unprepareWithActualHeldGate(IORecursiveLock *);VddUnprepareResult run(bool held);
};
}
#endif
