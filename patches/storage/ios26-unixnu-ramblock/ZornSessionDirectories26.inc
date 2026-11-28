/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Empty directory subset from UniXNU prepare-offline-data.py, 627c932a1573.
 * No user records, keys, preferences or existing directory metadata changes. */
extern unsigned native_ufs_store_mode(void);
extern bool zorn26_platform_recovery_ready(void);
#include "ZornWritableDataMount26.h"

/* Single PID1 writer; CDC reads values only. -1 means no completed result. */
int zorn26_session_dir_index, zorn26_session_dir_errno = -1, zorn26_launchd_activation_errno = -1;

static int zornSessionDirectoriesAttempted, zornSessionDirectoriesResult;

static int
zorn_session_directory_check(vnode_t vp, mount_t mount, vfs_context_t ctx)
{
    struct vnode_attr va;
    VATTR_INIT(&va);
    VATTR_WANTED(&va, va_uid); VATTR_WANTED(&va, va_gid); VATTR_WANTED(&va, va_mode);
    int error = vnode_getattr(vp, &va, ctx);
    if (!error && (vnode_vtype(vp) != VDIR || vnode_mount(vp) != mount ||
        !VATTR_IS_SUPPORTED(&va, va_uid) || !VATTR_IS_SUPPORTED(&va, va_gid) ||
        !VATTR_IS_SUPPORTED(&va, va_mode) || va.va_uid || va.va_gid ||
        (va.va_mode & 0022))) error = EINVAL;
    return error;
}

static int
zorn26_prepare_session_directories(proc_t p)
{
    static const struct { const char *path; bool create; } paths[] = {
        {"/private/var", false}, {"/private/var/db", false},
        {"/private/var/db/dslocal", true},
        {"/private/var/db/dslocal/nodes", true},
        {"/private/var/db/dslocal/nodes/Default", true},
        {"/private/var/db/dslocal/nodes/Default/users", true},
        {"/private/var/db/dslocal/nodes/Default/groups", true},
        {"/private/var/db/dslocal/nodes/Default/config", true},
        {"/private/var/containers", true}, {"/private/var/containers/Data", true},
        {"/private/var/containers/Data/Application", true},
        {"/private/var/preboot", true}, {"/private/var/Library", true},
    };
    if (proc_pid(p) != 1 || native_ufs_store_mode() != 2 || !zorn26_platform_recovery_ready())
        return EPERM;
    if (zornSessionDirectoriesAttempted) return zornSessionDirectoriesResult;
    zornSessionDirectoriesAttempted = 1;
    zornSessionDirectoriesResult = EIO;
    vfs_context_t ctx = vfs_context_current();
    mount_t mount = NULL;
    vnode_t vp = NULLVP, parent = NULLVP;
    vm_map_t map = current_map();
    mach_vm_address_t scratch = 0;
    const mach_vm_size_t size = vm_map_page_size(map);
    int error = 0;
    unsigned created = 0;
    for (unsigned i = 0; !error && i < sizeof(paths) / sizeof(paths[0]); ++i) {
        __atomic_store_n(&zorn26_session_dir_index, (int)i + 1, __ATOMIC_RELEASE);
        const char *path = paths[i].path;
        error = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, &vp, ctx);
        if (error == ENOENT && paths[i].create) {
            char parent_path[128];
            strlcpy(parent_path, path, sizeof(parent_path));
            char *slash = strrchr(parent_path, '/');
            if (!slash) { error = EINVAL; break; }
            *slash = 0;
            error = vnode_lookup(parent_path, VNODE_LOOKUP_NOFOLLOW, &parent, ctx);
            if (!error) error = zorn_session_directory_check(parent, mount, ctx);
            if (!error && !scratch && (size < sizeof(parent_path) ||
                mach_vm_allocate_kernel(map, &scratch, size, VM_MAP_KERNEL_FLAGS_ANYWHERE())
                    != KERN_SUCCESS)) error = ENOMEM;
            if (!error) error = copyout(path, scratch, strlen(path) + 1);
            if (!error && !zorn26_platform_recovery_ready()) error = EPERM;
            if (!error) {
                struct mkdir_args request = {.path = scratch, .mode = 0755};
                int32_t result = 0;
                error = mkdir(p, &request, &result);
                if (!error) ++created;
                else if (error == EEXIST) error = 0;
            }
            if (!error) error = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, &vp, ctx);
            if (!error) error = zorn_session_directory_check(vp, mount, ctx);
            if (!error) error = VNOP_FSYNC(vp, MNT_WAIT, ctx);
            if (!error) error = VNOP_FSYNC(parent, MNT_WAIT, ctx);
        }
        if (!error && !mount) {
            mount = vnode_mount(vp);
            if (!zorn26_writable_data_mount(mount)) error = EINVAL;
        }
        if (!error) error = zorn_session_directory_check(vp, mount, ctx);
        if (vp) { vnode_put(vp); vp = NULLVP; }
        if (parent) { vnode_put(parent); parent = NULLVP; }
    }
    if (vp) vnode_put(vp);
    if (parent) vnode_put(parent);
    if (scratch) mach_vm_deallocate_kernel(map, scratch, size);
    /* Keep partial creation on error. No removal, rollback or metadata rewrite. */
    zornSessionDirectoriesResult = error;
    printf("K80 session directory preparation result=%d created=%u\n", error, created);
    return error;
}
