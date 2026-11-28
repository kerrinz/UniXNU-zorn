// SPDX-License-Identifier: BSD-2-Clause-Patent
// Injected into the isolated build's pinned vfs_syscalls.c.
enum {
    ZORN_MIGRATION_COPY = 1,
    ZORN_MIGRATION_CLONE = 2,
    ZORN_MIGRATION_RENAME = 3,
};

extern int zorn26_stock_migration_trace_process(void);
extern void zorn26_stock_migration_fs_error(const char *, unsigned, int);

static void
zorn_migration_vnode_error(vnode_t vnode, unsigned operation, int error)
{
    if (error <= 0 || error > 255 || !vnode || !zorn26_stock_migration_trace_process()) {
        return;
    }
    // Resolve an existing iocount without allowing a new filesystem lookup.
    char path[MAXPATHLEN];
    size_t length = sizeof(path);
    if (vn_getpath_ext(vnode, NULL, path, &length, 0) == 0) {
        zorn26_stock_migration_fs_error(path, operation, error);
    }
}
