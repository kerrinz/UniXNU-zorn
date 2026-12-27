// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdbool.h>
// Private kernel CPU lock scope;never a hardware grant or firmware result.
// Initialize to zero. Successful begin requires a normal sleepable context;
// cleanup runs on every returned path and leaves raw output buffers untouched.
struct zorn26_scm_normal_scope { void *held; };
#ifdef __cplusplus
extern "C" {
#endif
bool zorn26_scm_normal_begin(struct zorn26_scm_normal_scope *);
void zorn26_scm_normal_end(struct zorn26_scm_normal_scope *);
#ifdef __cplusplus
}
#endif
static inline void zorn26_scm_normal_cleanup(struct zorn26_scm_normal_scope *s)
{ if(s->held)zorn26_scm_normal_end(s); }
