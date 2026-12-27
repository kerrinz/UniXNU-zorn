// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <kern/thread.h>
#ifdef __cplusplus
extern "C" {
#endif
// OS-integration adapter implemented against genuine Mach-private C headers.
// Returns the actual kernel result, releasing only a successful output ref.
kern_return_t ZornTouchStartThread26(thread_continue_t continuation, void *parameter);
void ZornTouchExitThread26(void);
#ifdef __cplusplus
}
#endif
