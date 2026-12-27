/* SPDX-License-Identifier: GPL-2.0-only */
#include "ZornGen7Smccc.h"
#include <stddef.h>
/* Actual target POD/entry ABI, without argument instances or instruction calls. */
static_assert(sizeof(uint64_t) == 8 && sizeof(void *) == 8);
static_assert(sizeof(ZornGen7SmcccArgs) == 64 && alignof(ZornGen7SmcccArgs) == 8);
static_assert(sizeof(ZornGen7SmcccResult) == 40 && alignof(ZornGen7SmcccResult) == 8);
static_assert(offsetof(ZornGen7SmcccArgs, x) == 0);
static_assert(offsetof(ZornGen7SmcccResult, x0) == 0);
static_assert(offsetof(ZornGen7SmcccResult, x1) == 8);
static_assert(offsetof(ZornGen7SmcccResult, x2) == 16);
static_assert(offsetof(ZornGen7SmcccResult, x3) == 24);
static_assert(offsetof(ZornGen7SmcccResult, x6) == 32);
static_assert(__is_same(decltype(&ZornGen7SmcccRawCall),
    void (*)(const ZornGen7SmcccArgs *, ZornGen7SmcccResult *)));
