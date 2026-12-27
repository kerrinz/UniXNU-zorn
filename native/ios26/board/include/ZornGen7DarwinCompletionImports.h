/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef ZORN_GEN7_DARWIN_COMPLETION_IMPORTS_H
#define ZORN_GEN7_DARWIN_COMPLETION_IMPORTS_H
#include <kern/kern_types.h>
#include <mach/kern_return.h>
/* Exact selected XNU kern/sched_prim.h signatures, not replacement definitions.
 * No private-header macro/SDK change. Actual executable symbols must be proved
 * against the retained image before reference binding; never success stubs.
 */
extern "C" wait_result_t assert_wait_deadline(event_t,wait_interrupt_t,uint64_t);
extern "C" wait_result_t thread_block(thread_continue_t);
extern "C" kern_return_t thread_wakeup_prim(event_t,boolean_t,wait_result_t);
static_assert(sizeof(event_t)==8 && sizeof(wait_result_t)==4 && sizeof(kern_return_t)==4,
    "Actual selected LP64 scheduler API widths");
#endif
