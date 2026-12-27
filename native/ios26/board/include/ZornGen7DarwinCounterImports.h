/* SPDX-License-Identifier: BSD-3-Clause */
#ifndef ZORN_GEN7_DARWIN_COUNTER_IMPORTS_H
#define ZORN_GEN7_DARWIN_COUNTER_IMPORTS_H
#include <stdint.h>
/* Exact declarations from the selected Darwin26/XNU12377 osfmk/arm/machine_routines.h.
 * EXPORT_HDRS retains them under Mach/PEXPERT private guards not enabled for
 * this component recipe. Actual current XNU12377 source and current full reference image contain BOTH
 * real functions; final-image raw CNTVCT/ISB bindings are checked per build. This file declares their exact existing private imports,
 * never replacement definitions/stubs, new kernel exports or SDK interfaces.
 * Target reference must bind the verified actual implementations of this image.
 * No arbitrary original addresses or compatibility return values are used.
 */
extern "C" uint64_t ml_get_hwclock(void);
extern "C" void ml_timebase_to_memory_fence(void);
#endif
