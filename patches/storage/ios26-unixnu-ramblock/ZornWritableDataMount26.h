/* The filesystem mode is fixed by the board build. */
#ifndef ZORN_WRITABLE_DATA_MOUNT26_H
#define ZORN_WRITABLE_DATA_MOUNT26_H

#ifdef ZORN_RETAINED_APFS_DATA
extern int zorn26_selected_apfs_mount(mount_t mount);
#endif

static inline int
zorn26_writable_data_mount(mount_t mount)
{
    if (vfs_isrdonly(mount) || strcmp(vfs_statfs(mount)->f_mntonname, "/private/var"))
        return 0;
#ifdef ZORN_RETAINED_APFS_DATA
    return !strcmp(vfs_statfs(mount)->f_fstypename, "apfs") && zorn26_selected_apfs_mount(mount);
#else
    return !strcmp(vfs_statfs(mount)->f_fstypename, "hfs");
#endif
}
#endif
