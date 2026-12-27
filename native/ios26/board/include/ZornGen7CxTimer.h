/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_CX_TIMER_H
#define ZORN_GEN7_CX_TIMER_H
#include <stdint.h>
#include <stddef.h>
namespace ZornGen7CxTimer {
enum class CounterDomain : uint32_t {
    Unknown, RawVirtualWithoutWorkaround, Physical, WorkaroundRequired, MemoryMapped
};
enum class Assessment : uint32_t {
    InputUnavailable, UnsupportedCounter, UnsupportedIrqState, SeedWritesReturned
};
struct Result {
    Assessment assessment;
    uint32_t samples_completed, seed_available;
    uint64_t measured_skew, seed;
};
/* Fresh Gen7.9.x CX timer calibration, only for an ALREADY admitted raw virtual
 * architectural counter with no required workaround. This source supports a
 * variant; no runtime counter/domain is selected or probed. The actual caller
 * must establish that this is the required firmware seed domain in the actual
 * epoch and that CX timer initialization is required, not infer it from an enum.
 * Linux may instead select physical/stable/MMIO sources; those refuse here.
 *
 * Requires an actual writable powered CX_MISC device mapping and an exclusive
 * eligible Darwin normal thread (not interrupt context), with standard IRQ state,
 * stable shared raw-counter domain and lifetime across both IRQ critical regions.
 * Size/enum checks, source declarations and a constructor are not owner rights.
 * No mapping, clock vote/frequency, counter provider, CPU affinity policy or
 * fallback to mach_absolute_time/ml_get_timebase is supplied. ml_get_hwclock
 * must be the real Darwin raw virtual implementation, not an API substitute.
 *
 * Darwin's real boolean IRQ API masks/restores A/I/F together, unlike a full
 * arbitrary DAIF-flags restore. Only all-enabled/all-masked A/I/F states are
 * supported; mixed states refuse before each critical region rather than pick
 * an interrupt policy. D is untouched by that API. Actual restore may process
 * urgent AST work; the real owner must remain stable through it. This is not
 * a general Linux local_irq_save replacement or caller-context qualification.
 * Source sixteen samples, unsigned64 arithmetic and both critical regions are
 * preserved for the supported state. Availability is separate from zero values.
 * This writes low then high; it does not read back, acknowledge completion,
 * publish a global initialized bit or establish GPU/GMU readiness. A target
 * exception/nonreturning call has no automatic IRQ recovery/reset/cleanup here.
 * No function, counter/MMIO/provider fixture or target API is executed by build.
 */
Result InitializeFreshGen7_9x(volatile void *mapped_cx_misc, size_t mapped_bytes,
    CounterDomain admitted_counter);
}
#endif
