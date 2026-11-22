// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#define ZORN_SCREEN_OPENER_PATH448 "/redwood/sbin/zorn-open-screen-probe"
#define ZORN_SCREEN_APP_PATH448 "/Applications/ScreenProbe.app/ScreenProbe"

enum ZornScreenProbeEvent448 {
    ZornScreenExecStarted448 = 1,
    ZornScreenExecSucceeded448 = 2,
    ZornScreenExecFailed448 = 4,
    ZornScreenPlanWaiting448 = 8,
    ZornScreenPlanDelivered448 = 16,
    ZornScreenPlanCopyFailed448 = 32,
};

static inline unsigned zorn_screen_probe_role448(const char *path)
{
    if (!path) return 0;
    if (!__builtin_strcmp(path, ZORN_SCREEN_OPENER_PATH448)) return 1;
    if (!__builtin_strcmp(path, ZORN_SCREEN_APP_PATH448)) return 2;
    return 0;
}

// Values 1-12 encode the original opener exit statuses 0-11.
static inline unsigned zorn_screen_probe_result448(const char *data, size_t size)
{
    static const char prefix[] = "K80 ScreenProbe opener ";
    static const char suffix[] = " status=";
    static const char *const states[] = {
        "foreground_request_accepted", "wrong_uid", "clock_unavailable",
        "plan_too_late_or_invalid", "plan_read_failed", "plan_timeout",
        "launch_services_unavailable", "bundle_lookup_unavailable", "bundle_registration_mismatch",
        "foreground_request_unavailable", "foreground_request_refused", "launch_services_exception",
    };
    const size_t head = sizeof(prefix) - 1, tail = sizeof(suffix) - 1;
    if (!data || size <= head || size > 96 || data[size - 1] != '\n' ||
        __builtin_memcmp(data, prefix, head)) return 0;
    for (size_t code = 0; code < sizeof(states)/sizeof(states[0]); ++code) {
        const size_t length = __builtin_strlen(states[code]);
        const size_t digits = code < 10 ? 1 : 2;
        if (size != head + length + tail + digits + 1 ||
            __builtin_memcmp(data + head, states[code], length) ||
            __builtin_memcmp(data + head + length, suffix, tail)) continue;
        const char *number = data + head + length + tail;
        if ((digits == 1 || number[0] == '1') && number[digits - 1] == (char)('0' + code % 10))
            return (unsigned)code + 1;
    }
    return 0;
}

#ifdef __cplusplus
extern "C" {
#endif
void zorn26_screen_probe_exec448(unsigned role, uint64_t unique, unsigned event);
void zorn26_screen_probe_stderr448(uint64_t unique, unsigned result);
bool zorn26_screen_probe_is_opener448(uint64_t unique);
void zorn26_screen_probe_snapshot448(unsigned *opener, unsigned *application, unsigned *result);
#ifdef __cplusplus
}
#endif
