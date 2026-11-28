/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* UniXNU-sheng 6a3d35c02504b712897799c5481952a61761325d,
 * package/BootWatchdogPolicy.c supplies the launchd override policy.
 * K80 retains every preceding job setting, checks exact snapshot bytes and
 * atomically replaces only this Data file before original launchd executes.
 * This does not implement IOWatchdog or change the independent recovery timer. */
#include "ZornStockWatchdogPolicyInput26.h"
extern unsigned native_ufs_store_mode(void);
extern bool zorn26_platform_recovery_ready(void);
#include "ZornWritableDataMount26.h"

static const char zorn26PolicyDirectory[] = "/private/var/db/com.apple.xpc.launchd";
static const char zorn26PolicyPath[] = "/private/var/db/com.apple.xpc.launchd/disabled.plist";
static const char zorn26PolicyTemporary[] = "/private/var/db/com.apple.xpc.launchd/.k80-watchdog-policy-new";
static int zorn26PolicyAttempted, zorn26PolicyResult;
static unsigned char zorn26PolicyReadback[2048];

static int
zorn26_policy_absent(const char *path, vfs_context_t ctx)
{
    vnode_t vp = NULLVP;
    int error = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, &vp, ctx);
    if (!error) {
        vnode_put(vp);
        return EEXIST;
    }
    return error == ENOENT ? 0 : error;
}

static int
zorn26_policy_matches(const char *path, const unsigned char *bytes, size_t length,
    mount_t mount, vfs_context_t ctx)
{
    vnode_t vp = NULLVP;
    int error = vnode_open(path, FREAD | O_NOFOLLOW, 0, 0, &vp, ctx);
    if (error) return error;
    struct vnode_attr va;
    VATTR_INIT(&va);
    VATTR_WANTED(&va, va_uid); VATTR_WANTED(&va, va_gid);
    VATTR_WANTED(&va, va_mode); VATTR_WANTED(&va, va_data_size);
    VATTR_WANTED(&va, va_nlink);
    error = vnode_getattr(vp, &va, ctx);
    if (!error && (vnode_vtype(vp) != VREG || vnode_mount(vp) != mount ||
        !VATTR_IS_SUPPORTED(&va, va_uid) || !VATTR_IS_SUPPORTED(&va, va_gid) ||
        !VATTR_IS_SUPPORTED(&va, va_mode) || !VATTR_IS_SUPPORTED(&va, va_data_size) ||
        !VATTR_IS_SUPPORTED(&va, va_nlink) || va.va_uid || va.va_gid ||
        (va.va_mode & 07777) != 0644 || va.va_nlink != 1 || va.va_data_size != length ||
        length > sizeof(zorn26PolicyReadback))) error = EINVAL;
    int resid = 0;
    if (!error) error = vn_rdwr(UIO_READ, vp, (caddr_t)zorn26PolicyReadback, (int)length, 0,
        UIO_SYSSPACE, IO_NOAUTH, vfs_context_ucred(ctx), &resid, vfs_context_proc(ctx));
    if (!error && (resid || memcmp(bytes, zorn26PolicyReadback, length))) error = EINVAL;
    int close_error = vnode_close(vp, FREAD, ctx);
    return error ? error : close_error;
}

static int
zorn26_stock_watchdog_policy(proc_t p)
{
    if (proc_pid(p) != 1 || native_ufs_store_mode() != 2 || !zorn26_platform_recovery_ready())
        return EPERM;
    if (zorn26PolicyAttempted) return zorn26PolicyResult;
    zorn26PolicyAttempted = 1;
    zorn26PolicyResult = EIO;
    vfs_context_t ctx = vfs_context_current();
    vnode_t directory = NULLVP, temp = NULLVP;
    mount_t mount = NULL;
    int error = 0, created = 0;
    vm_map_t map = current_map();
    mach_vm_address_t scratch = 0;
    const mach_vm_size_t scratch_size = vm_map_page_size(map);
    const char *parents[] = {"/private/var", "/private/var/db", zorn26PolicyDirectory};
    for (unsigned i = 0; i < sizeof(parents)/sizeof(parents[0]); ++i) {
        error = vnode_lookup(parents[i], VNODE_LOOKUP_NOFOLLOW, &directory, ctx);
        if (error) goto done;
        if (!mount) mount = vnode_mount(directory);
        struct vnode_attr va;
        VATTR_INIT(&va); VATTR_WANTED(&va, va_uid); VATTR_WANTED(&va, va_mode);
        error = vnode_getattr(directory, &va, ctx);
        if (!error && (vnode_vtype(directory) != VDIR || vnode_mount(directory) != mount ||
            !zorn26_writable_data_mount(mount) ||
            !VATTR_IS_SUPPORTED(&va, va_uid) || !VATTR_IS_SUPPORTED(&va, va_mode) ||
            va.va_uid || (va.va_mode & 0022))) error = EINVAL;
        if (error || i == 2) break;
        vnode_put(directory); directory = NULLVP;
    }
    if (error) goto done;
    error = ZORN26_POLICY_CREATE ? zorn26_policy_absent(zorn26PolicyPath, ctx) :
        zorn26_policy_matches(zorn26PolicyPath, zorn26PolicyBefore, sizeof(zorn26PolicyBefore), mount, ctx);
    if (error) goto done;
    if (scratch_size < 1024 || mach_vm_allocate_kernel(map, &scratch, scratch_size,
            VM_MAP_KERNEL_FLAGS_ANYWHERE()) != KERN_SUCCESS) { error = ENOMEM; goto done; }
    error = vnode_open(zorn26PolicyTemporary, O_CREAT | O_EXCL | O_NOFOLLOW | FWRITE, 0600, 0, &temp, ctx);
    if (error) goto done;
    created = 1;
    struct vnode_attr va;
    VATTR_INIT(&va); VATTR_SET(&va, va_uid, 0); VATTR_SET(&va, va_gid, 0); VATTR_SET(&va, va_mode, 0644);
    if (vnode_vtype(temp) != VREG || vnode_mount(temp) != mount) error = EINVAL;
    if (!error) error = vnode_setattr(temp, &va, ctx);
    int resid = 0;
    if (!error) error = vn_rdwr(UIO_WRITE, temp, (caddr_t)zorn26PolicyAfter, sizeof(zorn26PolicyAfter), 0,
        UIO_SYSSPACE, IO_NOAUTH | IO_UNIT, vfs_context_ucred(ctx), &resid, p);
    if (!error && resid) error = EIO;
    if (!error) error = VNOP_FSYNC(temp, MNT_WAIT, ctx);
    int close_error = vnode_close(temp, FWRITE, ctx); temp = NULLVP;
    if (!error) error = close_error;
    if (!error) error = zorn26_policy_matches(zorn26PolicyTemporary, zorn26PolicyAfter, sizeof(zorn26PolicyAfter), mount, ctx);
    if (!error) error = ZORN26_POLICY_CREATE ? zorn26_policy_absent(zorn26PolicyPath, ctx) :
        zorn26_policy_matches(zorn26PolicyPath, zorn26PolicyBefore, sizeof(zorn26PolicyBefore), mount, ctx);
    if (!error) error = copyout(zorn26PolicyTemporary, scratch, sizeof(zorn26PolicyTemporary));
    if (!error) error = copyout(zorn26PolicyPath, scratch + 0x200, sizeof(zorn26PolicyPath));
    if (!error) {
        struct rename_args request = {.from = scratch, .to = scratch + 0x200};
        int32_t result = 0;
        error = rename(p, &request, &result);
        if (!error) created = 0;
    }
    if (!error) error = VNOP_FSYNC(directory, MNT_WAIT, ctx);
    if (!error) error = zorn26_policy_matches(zorn26PolicyPath, zorn26PolicyAfter, sizeof(zorn26PolicyAfter), mount, ctx);
done:
    if (temp) vnode_close(temp, FWRITE, ctx);
    if (created && scratch && !copyout(zorn26PolicyTemporary, scratch, sizeof(zorn26PolicyTemporary))) {
        struct unlink_args request = {.path = scratch};
        int32_t result = 0;
        unlink(p, &request, &result);
    }
    if (scratch) mach_vm_deallocate_kernel(map, scratch, scratch_size);
    if (directory) vnode_put(directory);
    zorn26PolicyResult = error;
    printf("K80 stock watchdogd policy result=%d (independent recovery watchdog retained)\n", error);
    return error;
}
