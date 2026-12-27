// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <IOKit/IOLib.h>
struct PadScmResult {
    int64_t transport;
    uint64_t result;
};

static inline PadScmResult padScmCall(uint64_t function, uint32_t arguments,
    uint64_t arg0, uint64_t arg1 = 0, uint64_t arg2 = 0, uint64_t arg3 = 0)
{
    uint64_t next = function, cookie = 0;
    uint32_t curArgs = arguments;
    uint64_t cur0 = arg0, cur1 = arg1, cur2 = arg2, cur3 = arg3;
    unsigned busy = 0;
    for (unsigned attempt = 0; attempt < 10000; ++attempt) {
        register uint64_t x0 __asm__("x0") = next;
        register uint64_t x1 __asm__("x1") = curArgs;
        register uint64_t x2 __asm__("x2") = cur0;
        register uint64_t x3 __asm__("x3") = cur1;
        register uint64_t x4 __asm__("x4") = cur2;
        register uint64_t x5 __asm__("x5") = cur3;
        register uint64_t x6 __asm__("x6") = cookie;
        register uint64_t x7 __asm__("x7") = 0;
        __asm__ volatile("smc #0" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4), "+r"(x5), "+r"(x6), "+r"(x7)
            :: "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17", "memory");
        const int64_t status = static_cast<int64_t>(x0);
        if (status == 1) { // QCOM_SCM_INTERRUPTED, preserve the A6 continuation cookie.
            next = 1;
            cookie = x6;
        } else if (status == 3) { // QCOM_SCM_WAITQ_WAKE: acknowledge SMC call context in x2.
            next = (1u << 30) | (2u << 24) | (0x24u << 8) | 0x01u;
            curArgs = 1;
            cur0 = x2 & 0xffffffffu;
            cur1 = cur2 = cur3 = 0;
            cookie = 0;
        } else if (status == -12 && busy++ < 20) {
            next = function;
            curArgs = arguments;
            cur0 = arg0; cur1 = arg1; cur2 = arg2; cur3 = arg3;
            cookie = 0;
            IOSleep(30);
        } else {
            return {status, x1};
        }
    }
    return {-1, 0};
}
