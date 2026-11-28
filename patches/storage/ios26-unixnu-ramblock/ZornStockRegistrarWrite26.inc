/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "ZornStockRegistrarLine26.h"
static unsigned zornRegistrarOutcomes;
static unsigned zornCoordinatorOutcomes;
unsigned zorn26_coordinator_outcomes(void)
{
    return __atomic_load_n(&zornCoordinatorOutcomes, __ATOMIC_ACQUIRE);
}
unsigned zorn26_registrar_outcomes(void)
{
    return __atomic_load_n(&zornRegistrarOutcomes, __ATOMIC_ACQUIRE);
}

struct zorn_migration_text {
    unsigned bytes, truncated;
    char text[512];
};
static struct zorn_migration_text zornMigrationText[16];
static unsigned zornMigrationReserved, zornMigrationDropped;
unsigned zorn26_migration_text(unsigned index, char *text, unsigned *truncated,
                               unsigned *total, unsigned *dropped)
{
    *total = __atomic_load_n(&zornMigrationReserved, __ATOMIC_ACQUIRE);
    *dropped = __atomic_load_n(&zornMigrationDropped, __ATOMIC_ACQUIRE);
    if (index >= 16) return 0;
    unsigned bytes = __atomic_load_n(&zornMigrationText[index].bytes, __ATOMIC_ACQUIRE);
    if (!bytes) return 0;
    memcpy(text, zornMigrationText[index].text, bytes);
    *truncated = zornMigrationText[index].truncated;
    return bytes;
}

static void
zorn_commit_migration_text(const struct zorn_migration_text *input)
{
    if (!input->bytes) return;
    unsigned at = __atomic_load_n(&zornMigrationReserved, __ATOMIC_RELAXED);
    do {
        if (at == 16) {
            __atomic_fetch_add(&zornMigrationDropped, 1, __ATOMIC_RELAXED);
            return;
        }
    } while (!__atomic_compare_exchange_n(&zornMigrationReserved, &at, at+1, false,
                                          __ATOMIC_ACQ_REL, __ATOMIC_RELAXED));
    memcpy(zornMigrationText[at].text, input->text, input->bytes);
    zornMigrationText[at].truncated = input->truncated;
    __atomic_store_n(&zornMigrationText[at].bytes, input->bytes, __ATOMIC_RELEASE);
}

static void
zorn_read_migration_text(vnode_t vp, uio_t uio, proc_t p, struct zorn_migration_text *output)
{
    output->bytes = 0;
    if (!p || (strcmp(proc_best_name(p), "com.apple.migrationpluginwrapper") &&
               strcmp(proc_best_name(p), "migrationpluginwrapper"))) return;
    char path[32];
    size_t path_size = sizeof(path);
    if (vn_getpath_ext(vp, NULL, path, &path_size, 0) || strcmp(path, "/dev/null") ||
        !uio_isuserspace(uio)) return;
    user_ssize_t length = uio_resid(uio);
    if (length < 1 || length > 4096) return;
    const unsigned bytes = length < 512 ? (unsigned)length : 511;
    uio_t copy = uio_duplicate(uio);
    if (!copy) return;
    int error = uiomove(output->text, (int)bytes, copy);
    uio_free(copy);
    if (error || memchr(output->text, 0, bytes)) return;
    output->text[bytes] = 0;
    if (!zorn_log_field(output->text, "com.apple.calculator") &&
        !zorn_log_field(output->text, "com.apple.weather") &&
        !zorn_log_field(output->text, "SystemAppMigrator") &&
        !zorn_log_field(output->text, "staged_system_apps")) return;
    output->bytes = bytes;
    output->truncated = (user_ssize_t)bytes < length;
}

static bool
zorn_copy_log_line(uio_t uio, char *line, int length)
{
    uio_t copy = uio_duplicate(uio);
    if (!copy) return false;
    int error = uiomove(line, (int)length, copy);
    uio_free(copy);
    if (error || line[length-1] != '\n' || memchr(line, 0, (size_t)length)) return false;
    line[length-1] = 0;
    return true;
}

static __attribute__((noinline)) unsigned
zorn_read_coordinator_line(uio_t uio, int length)
{
    char line[2049];
    return zorn_copy_log_line(uio, line, length) ? zorn_coordinator_line(line) : 0;
}

static unsigned
zorn_registrar_write(vnode_t vp, uio_t uio, proc_t p, unsigned *ix)
{
    if (!p) return 0;
    const char *actor = proc_best_name(p);
    const int installer = !strcmp(actor, "installd");
    const int coordinator = !strcmp(actor, "installcoordinationd");
    if (!coordinator && !installer && strcmp(actor, "houji-system-apps")) return 0;
    const user_ssize_t length = uio_resid(uio);
    if (length < 1 || length > (coordinator ? 2048 : 384) ||
        !uio_isuserspace(uio)) return 0;
    char path[128];
    size_t size = sizeof(path);
    if (vn_getpath_ext(vp, NULL, path, &size, 0) ||
        strcmp(path, coordinator ? "/private/var/db/zorn-installcoordination.log" :
                     installer ? "/private/var/installd/Library/Logs/MobileInstallation/mobile_installation.log.0" :
                                 "/private/var/mobile/Library/Logs/UniXNU-system-apps.log")) return 0;
    if (coordinator) {
        *ix = zorn_read_coordinator_line(uio, (int)length);
        return 0;
    }
    char line[385];
    if (!zorn_copy_log_line(uio, line, (int)length)) return 0;
    return installer ? (zorn_installer_line(line) << 16) : zorn_registrar_line(line);
}
