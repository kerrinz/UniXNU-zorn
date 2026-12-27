// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "ZornTouchThread26.h"
#include <kern/sched.h>

_Static_assert(BASEPRI_KERNEL == 81, "Retained K80 thread priority must match XNU");

kern_return_t ZornTouchStartThread26(thread_continue_t continuation, void *parameter)
{
    thread_t thread = THREAD_NULL;
    const kern_return_t result = kernel_thread_start_priority(
        continuation, parameter, BASEPRI_KERNEL, &thread);
    if (result == KERN_SUCCESS) thread_deallocate(thread);
    return result;
}

void ZornTouchExitThread26(void)
{
    thread_terminate_self();
}
