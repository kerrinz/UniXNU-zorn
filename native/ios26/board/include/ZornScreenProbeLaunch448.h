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
    ZornScreenSignatureChecking449 = 64,
    ZornScreenSignaturePassed449 = 128,
    ZornScreenSignatureFailed449 = 256,
    ZornScreenThreadReleased449 = 512,
};

enum ZornScreenDisplayStage449 {
    ZornScreenDisplayWaiting449 = 1,
    ZornScreenDisplayReady449,
    ZornScreenDisplayPlanEligible449,
    ZornScreenDisplayPlanPublished449,
    ZornScreenDisplayWindowTimely449,
    ZornScreenDisplayPublicationLive449,
    ZornScreenDisplayWindowAdmitted449,
};

static inline unsigned zorn_screen_probe_role448(const char *path)
{
    if (!path) return 0;
    if (!__builtin_strcmp(path, ZORN_SCREEN_OPENER_PATH448)) return 1;
    if (!__builtin_strcmp(path, ZORN_SCREEN_APP_PATH448)) return 2;
    return 0;
}

#define ZORN_SCREEN_RESULT_LIMIT454 38

// The wire reserves zero and encodes a reported exit status plus one.
static inline unsigned zorn_screen_probe_result448(const char *data, size_t size)
{
    static const char prefix[] = "K80 ScreenProbe opener ";
    static const char suffix[] = " status=";
    static const char *const states[] = {
        "foreground_request_accepted", "wrong_uid", "clock_unavailable",
        "plan_too_late_or_invalid", "plan_read_failed", "plan_timeout",
        "launch_services_unavailable", "bundle_lookup_unavailable", "bundle_registration_mismatch",
        "foreground_request_unavailable", "foreground_request_refused", "launch_services_exception",
        "registry_url_conflict",
        "registry_bundle_unverified",
        "registry_mount_unverified",
        "registry_rebuild_unavailable",
        "registry_rebuild_refused",
        "registry_lookup_after_rebuild_failed",
        "registry_prepare_overran", "registry_lookup_overran",
        "registry_bundle_request_unavailable", "registry_bundle_request_refused",
        "registry_bundle_lookup_unavailable", "registry_bundle_container_unavailable",
        "registry_container_framework_unavailable", "registry_container_allocator_unavailable",
        "registry_container_allocation_failed", "registry_container_url_invalid",
        "registry_container_path_mismatch", "registry_container_filesystem_unverified",
        "registry_container_namespace_missing", "registry_container_access_denied",
        "foreground_service_framework_unavailable", "foreground_service_unavailable",
        "foreground_service_timeout", "foreground_service_refused",
        "foreground_service_reports_locked", "foreground_service_process_missing",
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
        if ((digits == 1 || number[0] == (char)('0' + code / 10)) && number[digits - 1] == (char)('0' + code % 10))
            return (unsigned)code + 1;
    }
    return 0;
}

enum { ZornScreenErrorBytes468 = 132 };
typedef struct {
    char text[ZornScreenErrorBytes468];
} ZornScreenError468;

static inline bool zorn_screen_probe_error468(const char *data, size_t size, ZornScreenError468 *out)
{
    static const char prefix[] = "K80 ScreenProbe error ";
    const size_t head = sizeof(prefix) - 1;
    if (!data || !out || size <= head || size > head + ZornScreenErrorBytes468 ||
        data[size - 1] != '\n' || __builtin_memcmp(data, prefix, head))
        return false;
    size_t width = 0;
    unsigned field = 0;
    for (size_t i = head; i + 1 < size; ++i) {
        const char c = data[i];
        const bool code = (field & 1) != 0;
        if (c == '/') {
            if (field >= 3 || !width || (code && width != 16)) return false;
            ++field;
            width = 0;
            continue;
        }
        ++width;
        if (code) {
            if (width > 16 || !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
        } else if (width > 48 || !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) {
            return false;
        }
    }
    if (field != 3 || width != 16) return false;
    const size_t bytes = size - head - 1;
    __builtin_memcpy(out->text, data + head, bytes);
    out->text[bytes] = 0;
    return true;
}

#ifdef __cplusplus
extern "C" {
#endif
void zorn26_screen_probe_exec448(unsigned role, uint64_t unique, unsigned event);
void zorn26_screen_probe_exec_stage449(uint64_t unique, unsigned event);
unsigned zorn26_screen_display_stage449(void);
void zorn26_screen_probe_stderr448(uint64_t unique, unsigned result);
bool zorn26_screen_probe_is_opener448(uint64_t unique);
void zorn26_screen_probe_set_error468(uint64_t unique, const ZornScreenError468 *error);
bool zorn26_screen_probe_error_snapshot468(ZornScreenError468 *error);
void zorn26_screen_probe_snapshot448(unsigned *opener, unsigned *application, unsigned *result);
#ifdef __cplusplus
}
#endif
