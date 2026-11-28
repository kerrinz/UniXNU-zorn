// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <sys/kauth.h>
#include <sys/proc.h>
#include "ZornStockMigrationWire.h"

static unsigned stockMigrationStaging;
extern "C" unsigned zorn26_initial_app_staging()
{
    return __atomic_load_n(&stockMigrationStaging, __ATOMIC_ACQUIRE);
}

static unsigned stockMigrationSample;
static int stockMigrationReporter;

extern "C" unsigned zorn26_stock_migration_sample()
{
    return __atomic_load_n(&stockMigrationSample, __ATOMIC_ACQUIRE);
}

static int
zorn26_stock_migration SYSCTL_HANDLER_ARGS
{
    (void)arg1;
    (void)arg2;
#ifdef ZORN_POPULATED_MIGRATION_CONTROL
    const bool selected = native_ufs_store_mode() == 2;
#else
    const bool selected = zorn26_isolated_data_selected();
#endif
    if (!selected || !req->p || !req->newptr ||
        req->newlen != sizeof(int) || kauth_cred_getuid(kauth_cred_get()) != 501)
        return EPERM;
    const int pid = proc_pid(req->p);
    char name[32] = {};
    proc_name(pid, name, sizeof(name));
    if (strcmp(name, ZORN_MIGRATION_PROBE_PROCESS))
        return EPERM;
    int value = 0;
    const int error = sysctl_handle_int(oidp, &value, 0, req);
    if (error)
        return error;
    const unsigned sample = value;
    const unsigned sequence = zorn_migration_sequence(sample);
    const unsigned version = sample & 0xff000000u;
    const bool staging = (sample & ~ZORN_MIGRATION_STAGING_FLAGS) == ZORN_MIGRATION_STAGING_VERSION;
    if (!staging && ((version != ZORN_MIGRATION_SAMPLE_VERSION && version != ZORN_MIGRATION_SAMPLE_V2) ||
        sequence == 0 || sequence > ZORN_MIGRATION_MAX_SAMPLES))
        return EINVAL;
    int owner = 0;
    if (!__atomic_compare_exchange_n(&stockMigrationReporter, &owner, pid, false,
                                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE) && owner != pid)
        return EBUSY;
    if (staging) {
        unsigned empty = 0;
        return __atomic_compare_exchange_n(&stockMigrationStaging, &empty, sample, false,
                                           __ATOMIC_RELEASE, __ATOMIC_RELAXED) ? 0 : EALREADY;
    }
    unsigned previous = zorn26_stock_migration_sample();
    if ((previous && (previous & 0xff000000u) != version) ||
        zorn_migration_sequence(previous) >= sequence ||
        !__atomic_compare_exchange_n(&stockMigrationSample, &previous, sample, false,
                                     __ATOMIC_RELEASE, __ATOMIC_RELAXED))
        return EALREADY;
    return 0;
}

SYSCTL_PROC(_kern, OID_AUTO, zorn26_stock_migration, CTLTYPE_INT | CTLFLAG_WR |
    CTLFLAG_ANYBODY | CTLFLAG_LOCKED, nullptr, 0, zorn26_stock_migration, "I",
    "Isolated K80 stock app migration observation");
