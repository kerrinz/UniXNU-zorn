// SPDX-License-Identifier: BSD-2-Clause-Patent
// Scoped notifications from XNU's KAUTH_SCOPE_FILEOP, never authorization.

static bool zorn26_migration_fileops_selected()
{
#ifdef ZORN_POPULATED_MIGRATION_CONTROL
    return native_ufs_store_mode() == 2;
#else
    return zorn26_isolated_data_selected();
#endif
}

static kauth_listener_t stockMigrationFileListener;
static unsigned stockMigrationFileResult;
static unsigned stockMigrationFileErrors;
static unsigned stockMigrationPathMask;
#ifdef ZORN_POPULATED_MIGRATION_CONTROL
static unsigned coordinatorFileEvents;
extern "C" unsigned zorn26_coordinator_file_events()
{
    return __atomic_load_n(&coordinatorFileEvents, __ATOMIC_ACQUIRE);
}
#endif
static_assert(sizeof(unsigned) == 4);

static const char *stockMigrationVarRelative(const char *path)
{
    if (!path)
        return nullptr;
    if (!strncmp(path, "/private/var/", 13))
        return path + 13;
    if (!strncmp(path, "/var/", 5))
        return path + 5;
    return nullptr;
}

static unsigned stockMigrationActor()
{
    char name[33] = {}; // XNU's p_name is 2 * MAXCOMLEN plus a terminator.
    proc_selfname(name, sizeof(name));
    if (!strcmp(name, "installcoordinationd")) return 1;
    if (!strcmp(name, "installd")) return 2;
    if (!strcmp(name, "datamigrator") || !strcmp(name, "com.apple.datamigrator")) return 3;
    if (!strcmp(name, "migrationpluginwrapper") ||
        !strcmp(name, "com.apple.migrationpluginwrapper")) return 4;
    return 5;
}

extern "C" int zorn26_stock_migration_trace_process()
{
    return zorn26_migration_fileops_selected() && stockMigrationActor() != 5;
}

extern "C" void zorn26_stock_migration_fs_error(const char *path, unsigned operation, int error)
{
    const auto relative = stockMigrationVarRelative(path);
    if (!relative || operation < 1 || operation > 3 || error <= 0 || error > 255)
        return;
    constexpr char calculator[] = "staged_system_apps/Calculator.app";
    constexpr char weather[] = "staged_system_apps/Weather.app";
    unsigned shift;
    if (!strncmp(relative, calculator, sizeof(calculator) - 1) &&
        (relative[sizeof(calculator) - 1] == 0 || relative[sizeof(calculator) - 1] == '/'))
        shift = 0;
    else if (!strncmp(relative, weather, sizeof(weather) - 1) &&
             (relative[sizeof(weather) - 1] == 0 || relative[sizeof(weather) - 1] == '/'))
        shift = 16;
    else
        return;
    const unsigned event = (operation << 8) | unsigned(error);
    unsigned old = __atomic_load_n(&stockMigrationFileErrors, __ATOMIC_RELAXED);
    while (!(old & (0xffffu << shift)) &&
           !__atomic_compare_exchange_n(&stockMigrationFileErrors, &old, old | (event << shift),
                                        false, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {}
}

extern "C" unsigned zorn26_stock_migration_fs_errors()
{
    return __atomic_load_n(&stockMigrationFileErrors, __ATOMIC_ACQUIRE);
}

static int stockMigrationFileOp(kauth_cred_t, void *, kauth_action_t action,
                                uintptr_t arg0, uintptr_t arg1, uintptr_t, uintptr_t)
{
    if (action == KAUTH_FILEOP_EXEC) {
        const auto path = reinterpret_cast<const char *>(arg1);
#ifdef ZORN_MIGRATION_CATALOG26
        ZornMigrationCatalog26::recordExec(migrationObservations, path);
#endif
#ifdef ZORN_POPULATED_MIGRATION_CONTROL
        if (path && !strcmp(path, "/System/Library/PrivateFrameworks/InstallCoordination.framework/"
                                  "Support/installcoordinationd"))
            __atomic_fetch_or(&coordinatorFileEvents, 0x20000, __ATOMIC_RELEASE);
#endif
        static const char *const executables[] = {
            "/usr/libexec/usermanagerd", "/redwood/sbin/zorn-stage-stock-apps",
            "/sbin/launchd.ios", "/usr/libexec/zorn-app-check",
            ("/System/Library/PrivateFrameworks/DataMigration.framework/XPCServices/"
             "com.apple.datamigrator.xpc/com.apple.datamigrator"),
        };
        for (unsigned i = 0; path && i < sizeof(executables) / sizeof(executables[0]); ++i) {
            if (!strcmp(path, executables[i])) {
                __atomic_fetch_or(&stockMigrationPathMask, 1u << i, __ATOMIC_RELAXED);
                break;
            }
        }
        return KAUTH_RESULT_DEFER;
    }
    if (action == KAUTH_FILEOP_OPEN) {
        const auto path = reinterpret_cast<const char *>(arg1);
        if (!path)
            return KAUTH_RESULT_DEFER;
#ifdef ZORN_MIGRATION_CATALOG26
        ZornMigrationCatalog26::recordOpen(migrationObservations, path, []() {
            const unsigned actor = stockMigrationActor();
            return actor == 3 || actor == 4;
        });
#endif
        unsigned bit = 0;
        const auto relative = stockMigrationVarRelative(path);
#ifdef ZORN_POPULATED_MIGRATION_CONTROL
        if (relative && !strcmp(relative, "db/zorn-installcoordination.log")) {
            char actor[33] = {};
            proc_selfname(actor, sizeof(actor));
            unsigned event = !strcmp(actor, "zorn-stage-stock-apps") ? 0x40000 :
                             !strcmp(actor, "installcoordinationd") || !strcmp(actor, "launchd") ||
                             !strcmp(actor, "launchd.ios") || !strcmp(actor, "xpcproxy") ? 0x80000 : 0;
            if (event) __atomic_fetch_or(&coordinatorFileEvents, event, __ATOMIC_RELEASE);
        }
#endif
        if (relative && !strcmp(relative, "staged_system_apps/Calculator.app/Info.plist"))
            bit = 6;
        else if (relative && !strcmp(relative, "staged_system_apps/Weather.app/Info.plist"))
            bit = 7;
        else if (!strcmp(path, "/System/Library/DataClassMigrators/SystemAppMigrator.migrator/SystemAppMigrator"))
            bit = 5;
        if (bit) {
            const auto actor = stockMigrationActor();
            if (actor == 3 || actor == 4)
                __atomic_fetch_or(&stockMigrationPathMask, 1u << bit, __ATOMIC_RELAXED);
            else if (bit != 5 && (actor == 1 || actor == 2))
                __atomic_fetch_or(&stockMigrationPathMask, 1u << (bit + 2), __ATOMIC_RELAXED);
        }
        return KAUTH_RESULT_DEFER;
    }
    if (action != KAUTH_FILEOP_DELETE && action != KAUTH_FILEOP_RENAME)
        return KAUTH_RESULT_DEFER;

    const bool move = action == KAUTH_FILEOP_RENAME;
    const auto relative = stockMigrationVarRelative(reinterpret_cast<const char *>(move ? arg0 : arg1));
    if (!relative)
        return KAUTH_RESULT_DEFER;
    unsigned mask = 0;
    if (!strcmp(relative, "staged_system_apps/Calculator.app")) mask = 0x000000ff;
    else if (!strcmp(relative, "staged_system_apps/Weather.app")) mask = 0x0000ff00;
    else if (!strcmp(relative, "staged_system_apps")) mask = 0x0000ffff;
    if (!mask)
        return KAUTH_RESULT_DEFER;

    constexpr char container[] = "containers/Bundle/Application/";
    const auto destination = stockMigrationVarRelative(reinterpret_cast<const char *>(move ? arg1 : 0));
    unsigned kind = 1; // delete
    if (move)
        kind = destination && !strncmp(destination, container, sizeof(container) - 1) ? 2 : 3;
    if (mask == 0xffff)
        kind = move ? 5 : 4; // entire inbox
    const unsigned event = (stockMigrationActor() << 4) | kind;
    unsigned old = __atomic_load_n(&stockMigrationFileResult, __ATOMIC_RELAXED);
    unsigned next;
    do {
        next = old;
        if ((mask & 0xff) && !(old & 0xff)) next |= event;
        if ((mask & 0xff00) && !(old & 0xff00)) next |= event << 8;
    } while (next != old &&
             !__atomic_compare_exchange_n(&stockMigrationFileResult, &old, next, false,
                                          __ATOMIC_RELEASE, __ATOMIC_RELAXED));
    return KAUTH_RESULT_DEFER;
}

extern "C" void zorn26_start_stock_migration_fileops()
{
    if (zorn26_migration_fileops_selected() && !stockMigrationFileListener) {
        stockMigrationFileListener = kauth_listen_scope(KAUTH_SCOPE_FILEOP, stockMigrationFileOp, nullptr);
        if (stockMigrationFileListener) {
            // Distinguish a capable listener with no file opens from older captures.
            __atomic_fetch_or(&stockMigrationPathMask, 0x8000u, __ATOMIC_RELAXED);
            __atomic_fetch_or(&stockMigrationFileResult, UINT32_C(0x80000000), __ATOMIC_RELEASE);
        }
    }
}

extern "C" unsigned zorn26_stock_migration_fileops()
{
    return __atomic_load_n(&stockMigrationFileResult, __ATOMIC_ACQUIRE);
}

extern "C" unsigned zorn26_stock_migration_path_mask()
{
    return __atomic_load_n(&stockMigrationPathMask, __ATOMIC_RELAXED);
}

static unsigned stockMigrationExitStatus[2];

extern "C" void zorn26_migration_process_exit(const char *name, unsigned status)
{
    if (!name || !zorn26_migration_fileops_selected())
        return;
    unsigned role;
    if (!strcmp(name, "zorn-stage-stock-apps")) role = 0;
    else if (!strcmp(name, "zorn-app-check")) role = 1;
    else return;
    unsigned empty = 0;
    __atomic_compare_exchange_n(&stockMigrationExitStatus[role], &empty,
                                0x10000u | (status & 0xffffu), false,
                                __ATOMIC_RELAXED, __ATOMIC_RELAXED);
}

extern "C" unsigned zorn26_migration_exit_status(unsigned role)
{
    return role < 2 ? __atomic_load_n(&stockMigrationExitStatus[role], __ATOMIC_RELAXED) : 0;
}
