/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_NATIVE_REGULATOR_TIME_H
#define ZORN_GEN7_NATIVE_REGULATOR_TIME_H
#include <mach/mach_time.h>
#include <kern/clock.h>
#include <stdint.h>
namespace ZornGen7Rpmh {namespace NativeRegulatorTime {
// Genuine native continuous ticks include sleep;convert through actual selected
// kernel timebase. Not calendar boot epoch,host time or supplied clock outcome.
// Root owns initialized actual native timebase/current boot epoch and same
// persistent last_off cell. Numbers/checks do not establish that lifecycle.
inline bool nowNanoseconds(uint64_t &ns)
{
    const uint64_t ticks=mach_continuous_time();uint64_t actual;
    absolutetime_to_nanoseconds(ticks,&actual);
    if (actual>uint64_t(INT64_MAX)) return false;ns=actual;return true;
}
inline bool remainingMicroseconds(const volatile uint64_t *last,uint32_t off_on,uint32_t &remaining)
{
    const uintptr_t at=reinterpret_cast<uintptr_t>(last);
    if (!at || (at&7u) || at>UINTPTR_MAX-7u) return false;
    const uint64_t prior=__atomic_load_n(last,__ATOMIC_RELAXED),delta=uint64_t(off_on)*1000u;
    if (prior>uint64_t(INT64_MAX)-delta) return false;
    const uint64_t end=prior+delta;uint64_t now;if (!nowNanoseconds(now)) return false;
    const uint64_t us=end>now?(end-now)/1000u:0; // Source signed delta truncates toward0;only positive delays.
    if (us>UINT32_MAX) return false;remaining=uint32_t(us);return true;
}
}}
#endif
