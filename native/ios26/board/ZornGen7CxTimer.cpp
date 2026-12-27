/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7CxTimer.h"
#include "ZornGen7DarwinCounterImports.h"
#include <arm/machine_routines.h>
#include <libkern/OSAtomic.h>
#include <libkern/OSByteOrder.h>
namespace ZornGen7CxTimer {
static bool standard_irq_state()
{
    // Actual Darwin DAIFSC_STANDARD_DISABLE is7: F/I/A bits6/7/8.
    // The public boolean helper cannot restore independently masked A/F.
    constexpr uint64_t aif = (uint64_t(1)<<6) | (uint64_t(1)<<7) | (uint64_t(1)<<8);
    const uint64_t state = __builtin_arm_rsr64("DAIF") & aif;
    return state == 0 || state == aif;
}
static uint64_t raw_counter()
{
    const uint64_t value = ml_get_hwclock();
    // Real Darwin ordering function: actual selected source/image, no stub.
    ml_timebase_to_memory_fence();
    return value;
}
static void write_counter(volatile void *base, uint64_t value)
{
    // Actual adreno_cx_misc_regwrite orders prior writes before EACH store.
    OSSynchronizeIO();
    OSWriteLittleInt32(base, size_t(0x80u)*4u, static_cast<uint32_t>(value));
    OSSynchronizeIO();
    OSWriteLittleInt32(base, size_t(0x81u)*4u, static_cast<uint32_t>(value >> 32));
}
Result InitializeFreshGen7_9x(volatile void *mapped_cx_misc, size_t mapped_bytes,
    CounterDomain admitted_counter)
{
    Result result{};
    result.assessment = Assessment::UnsupportedCounter;
    if (admitted_counter != CounterDomain::RawVirtualWithoutWorkaround)
        return result;
    result.assessment = Assessment::InputUnavailable;
    constexpr size_t end_byte = size_t(0x82u)*4u;
    const uintptr_t base = reinterpret_cast<uintptr_t>(mapped_cx_misc);
    if (!base || (base & 3u) || mapped_bytes < end_byte ||
        base > UINTPTR_MAX - (end_byte - 1))
        return result;
    result.assessment = Assessment::UnsupportedIrqState;
    if (!standard_irq_state())
        return result;
    uint64_t skew = 0;
    const boolean_t prior_irq = ml_set_interrupts_enabled(FALSE);
    for (unsigned i=0; i<16; ++i) {
        const uint64_t t1 = raw_counter();
        const uint64_t t2 = raw_counter();
        write_counter(mapped_cx_misc, t2);
        // Source mb(): complete the two stores before the next raw time read.
        OSSynchronizeIO();
        const uint64_t t3 = raw_counter();
        skew += (t3-t2) - (t2-t1);
    }
    (void)ml_set_interrupts_enabled(prior_irq);
    // Preserve exact source unsigned modulo arithmetic, not a clamp/default.
    skew = (skew + uint64_t(16u/2u))/16u;
    result.samples_completed = 16;
    result.measured_skew = skew;
    if (!standard_irq_state())
        return result;
    const boolean_t seed_prior_irq = ml_set_interrupts_enabled(FALSE);
    const uint64_t seed = raw_counter() + skew;
    write_counter(mapped_cx_misc, seed);
    (void)ml_set_interrupts_enabled(seed_prior_irq);
    result.seed = seed;
    result.seed_available = 1;
    result.assessment = Assessment::SeedWritesReturned;
    return result;
}
}
