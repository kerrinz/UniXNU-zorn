#include "ZornLSDVfs26.h"
#include <string.h>

static uint64_t zorn_lsd_uniqueid;
static uint32_t zorn_lsd_pid;
static uint32_t zorn_lsd_reservations;
static uint32_t zorn_lsd_copy_errors;
static uint32_t zorn_lsd_unclassified;
static uint32_t zorn_lsd_db_enoent_stored;
static char zorn_lsd_db_enoent_suffix[32];
static uint32_t zorn_lsd_groups[ZornLSDVfsGroups26];

static bool
zorn26_lsd_path_prefix(const char *path, const char *prefix)
{
    size_t length = strlen(prefix);
    return strncmp(path, prefix, length) == 0 &&
           (path[length] == '/' || path[length] == '\0');
}

static int
zorn26_lsd_path_group(const char *path)
{
    if (strncmp(path, "/private/", 9) == 0) {
        path += 8;
    }
    if (zorn26_lsd_path_prefix(path, "/var/db/com.apple.lsd") ||
        zorn26_lsd_path_prefix(path, "/var/db/lsd")) {
        return 0;
    }
    if (zorn26_lsd_path_prefix(path, "/var/containers") ||
        zorn26_lsd_path_prefix(path, "/var/mobile/Containers")) {
        return 1;
    }
    if (zorn26_lsd_path_prefix(path, "/var/mobile/Library/Caches") ||
        zorn26_lsd_path_prefix(path, "/var/mobile/Library/MobileInstallation")) {
        return 2;
    }
    return -1;
}

static unsigned
zorn26_lsd_outcome(int native_error)
{
    if (native_error == ENOTSUP || native_error == EOPNOTSUPP) {
        return 5;
    }
    switch (native_error) {
    case 0: return 0;
    case ENOENT: return 1;
    case EACCES: case EPERM: return 2;
    case EROFS: return 3;
    case ENOSPC: case EDQUOT: case ENOMEM: return 4;
    case EINVAL: return 6;
    default: return 7;
    }
}

static void
zorn26_lsd_vfs_note(uint64_t id, unsigned operation, user_addr_t address,
    bool user_path, int native_error)
{
    if (!id || !user_path || !address || operation > ZornLSDVfsStat26) {
        return;
    }
    uint64_t owner = __atomic_load_n(&zorn_lsd_uniqueid, __ATOMIC_ACQUIRE);
    if (owner && owner != id) {
        return;
    }
    proc_t proc = current_proc();
    if (!proc || proc_uniqueid(proc) != id ||
        strcmp(proc_best_name(proc), "lsd") != 0) {
        return;
    }
    if (!owner && __atomic_compare_exchange_n(&zorn_lsd_uniqueid, &owner, id,
        false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        __atomic_store_n(&zorn_lsd_pid, (uint32_t)proc_pid(proc), __ATOMIC_RELEASE);
    }
    if ((owner && owner != id) || !__atomic_load_n(&zorn_lsd_pid, __ATOMIC_ACQUIRE)) {
        return;
    }

    // Copy and classify before taking one of the 512 watched samples.
    // The ed2b48d3 page showed 500 of 512 samples were outside the three prefixes.
    char path[128];
    size_t copied = 0;
    if (copyinstr(address, path, sizeof(path), &copied)) {
        __atomic_add_fetch(&zorn_lsd_copy_errors, 1, __ATOMIC_RELEASE);
        return;
    }
    int group = zorn26_lsd_path_group(path);
    if (group == 0 && native_error == ENOENT) {
        const char *normalized = path;
        if (strncmp(normalized, "/private/", 9) == 0) normalized += 8;
        if (zorn26_lsd_path_prefix(normalized, "/var/db/lsd") &&
            !zorn26_lsd_path_prefix(normalized, "/var/db/com.apple.lsd") &&
            __atomic_exchange_n(&zorn_lsd_db_enoent_stored, 1, __ATOMIC_ACQ_REL) == 0) {
            const char *rest = normalized + 11;
            if (*rest == '/') ++rest;
            char local[32] = {};
            for (unsigned i = 0; rest[i] && i < 31; ++i)
                local[i] = (rest[i] >= 32 && rest[i] < 127) ? rest[i] : '?';
            memcpy(zorn_lsd_db_enoent_suffix, local, sizeof local);
        }
    }
    if (group < 0) {
        uint32_t unseen = __atomic_load_n(&zorn_lsd_unclassified, __ATOMIC_RELAXED);
        do {
            if (unseen == UINT32_MAX) {
                return;
            }
        } while (!__atomic_compare_exchange_n(&zorn_lsd_unclassified, &unseen,
            unseen + 1, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED));
        return;
    }
    uint32_t reservation = __atomic_load_n(&zorn_lsd_reservations, __ATOMIC_RELAXED);
    do {
        if (reservation == ZornLSDVfsBudget26) {
            return;
        }
    } while (!__atomic_compare_exchange_n(&zorn_lsd_reservations, &reservation,
        reservation + 1, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED));
    uint32_t bits = (1U << (16 + operation)) |
        (1U << (21 + zorn26_lsd_outcome(native_error)));
    const char *database = path;
    if (strncmp(database, "/private/", 9) == 0) database += 8;
    if (zorn26_lsd_path_prefix(database, "/var/db/com.apple.lsd")) bits |= 1u << 29;
    uint32_t value = __atomic_load_n(&zorn_lsd_groups[group], __ATOMIC_RELAXED);
    while (!__atomic_compare_exchange_n(&zorn_lsd_groups[group], &value,
        (value + 1) | bits, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {
    }
}

void
zorn26_lsd_vfs_snapshot(ZornLSDVfs26 *out)
{
    out->pid = __atomic_load_n(&zorn_lsd_pid, __ATOMIC_ACQUIRE);
    if (!out->pid) {
        return;
    }
    for (unsigned i = 0; i < ZornLSDVfsGroups26; ++i) {
        out->group[i] = __atomic_load_n(&zorn_lsd_groups[i], __ATOMIC_ACQUIRE);
    }
    out->copy_errors = __atomic_load_n(&zorn_lsd_copy_errors, __ATOMIC_ACQUIRE);
    out->unclassified = __atomic_load_n(&zorn_lsd_unclassified, __ATOMIC_ACQUIRE);
    out->reserved = __atomic_load_n(&zorn_lsd_reservations, __ATOMIC_RELAXED);
    memcpy(out->db_enoent_suffix, zorn_lsd_db_enoent_suffix, sizeof out->db_enoent_suffix);
}
