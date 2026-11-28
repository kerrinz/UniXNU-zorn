/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Optional comparison for the exact empty seed from houji 98bc0960f960.
 * Retire it before stock launchd tasks run. Preserve the original inode under
 * a fixed exclusive backup name; never rewrite or synthesize persona data. */
#include <sys/stdio.h>
#include "ZornStockPersonaTemplateInput26.h"
extern unsigned native_ufs_store_mode(void);
extern bool zorn26_platform_recovery_ready(void);
#include "ZornWritableDataMount26.h"

static const char zorn26PersonaDirectory[] = "/private/var/keybags";
static const char zorn26PersonaPath[] = "/private/var/keybags/persona.kb";
static const char zorn26PersonaBackup[] = "/private/var/keybags/.k80-persona-empty-v1";
static int zorn26PersonaTemplateAttempted, zorn26PersonaTemplateResult;

static int
zorn26_persona_template_open(const char *path, mount_t mount, vfs_context_t ctx,
    vnode_t *output, uint64_t *fileid)
{
    vnode_t vp = NULLVP;
    int error = vnode_open(path, FREAD | O_NOFOLLOW, 0, 0, &vp, ctx);
    if (error) return error;
    struct vnode_attr va;
    VATTR_INIT(&va);
    VATTR_WANTED(&va, va_uid); VATTR_WANTED(&va, va_gid);
    VATTR_WANTED(&va, va_mode); VATTR_WANTED(&va, va_data_size);
    VATTR_WANTED(&va, va_nlink); VATTR_WANTED(&va, va_fileid);
    error = vnode_getattr(vp, &va, ctx);
    if (!error && (vnode_vtype(vp) != VREG || vnode_mount(vp) != mount ||
        !VATTR_IS_SUPPORTED(&va, va_uid) || !VATTR_IS_SUPPORTED(&va, va_gid) ||
        !VATTR_IS_SUPPORTED(&va, va_mode) || !VATTR_IS_SUPPORTED(&va, va_data_size) ||
        !VATTR_IS_SUPPORTED(&va, va_nlink) || !VATTR_IS_SUPPORTED(&va, va_fileid) ||
        va.va_uid || va.va_gid || (va.va_mode & 07777) != 0600 || va.va_nlink != 1 ||
        va.va_data_size != sizeof(zorn26PersonaEmpty))) error = EINVAL;
    unsigned char readback[sizeof(zorn26PersonaEmpty)];
    int resid = 0;
    if (!error) error = vn_rdwr(UIO_READ, vp, (caddr_t)readback, sizeof(readback), 0,
        UIO_SYSSPACE, IO_NOAUTH, vfs_context_ucred(ctx), &resid, vfs_context_proc(ctx));
    if (!error && (resid || memcmp(zorn26PersonaEmpty, readback, sizeof(readback)))) error = EINVAL;
    if (error) { vnode_close(vp, FREAD, ctx); return error; }
    *output = vp;
    *fileid = va.va_fileid;
    return 0;
}

static int
zorn26_persona_template_absent(const char *path, vfs_context_t ctx)
{
    vnode_t vp = NULLVP;
    int error = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, &vp, ctx);
    if (!error) { vnode_put(vp); return EEXIST; }
    return error == ENOENT ? 0 : error;
}

static int
zorn26_stock_persona_template(proc_t p)
{
    if (proc_pid(p) != 1 || native_ufs_store_mode() != 2 || !zorn26_platform_recovery_ready())
        return EPERM;
    if (zorn26PersonaTemplateAttempted) return zorn26PersonaTemplateResult;
    zorn26PersonaTemplateAttempted = 1;
    zorn26PersonaTemplateResult = EIO;
    vfs_context_t ctx = vfs_context_current();
    vnode_t directory = NULLVP, original = NULLVP, backup = NULLVP;
    mount_t mount = NULL;
    uint64_t before_id = 0, after_id = 0;
    int error = 0, renamed = 0;
    vm_map_t map = current_map();
    mach_vm_address_t scratch = 0;
    const mach_vm_size_t scratch_size = vm_map_page_size(map);
    const char *parents[] = {"/private/var", zorn26PersonaDirectory};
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
        if (error || i == 1) break;
        vnode_put(directory); directory = NULLVP;
    }
    if (!error) error = zorn26_persona_template_absent(zorn26PersonaBackup, ctx);
    if (!error) error = zorn26_persona_template_open(zorn26PersonaPath, mount, ctx, &original, &before_id);
    if (!error) error = VNOP_FSYNC(original, MNT_WAIT, ctx);
    if (error) goto done;
    if (scratch_size < 1024 || mach_vm_allocate_kernel(map, &scratch, scratch_size,
            VM_MAP_KERNEL_FLAGS_ANYWHERE()) != KERN_SUCCESS) { error = ENOMEM; goto done; }
    error = copyout(zorn26PersonaPath, scratch, sizeof(zorn26PersonaPath));
    if (!error) error = copyout(zorn26PersonaBackup, scratch + 0x200, sizeof(zorn26PersonaBackup));
    if (!error && !zorn26_platform_recovery_ready()) error = EPERM;
    if (!error) {
        struct renameatx_np_args request = {.fromfd = AT_FDCWD, .from = scratch,
            .tofd = AT_FDCWD, .to = scratch + 0x200, .flags = RENAME_EXCL};
        int32_t result = 0;
        error = renameatx_np(p, &request, &result);
        if (!error) renamed = 1;
    }
    if (!error) error = VNOP_FSYNC(directory, MNT_WAIT, ctx);
    if (!error) error = zorn26_persona_template_open(zorn26PersonaBackup, mount, ctx, &backup, &after_id);
    if (!error && before_id != after_id) error = EINVAL;
    if (!error) error = zorn26_persona_template_absent(zorn26PersonaPath, ctx);
done:
    if (backup) { int e = vnode_close(backup, FREAD, ctx); if (!error) error = e; }
    if (original) { int e = vnode_close(original, FREAD, ctx); if (!error) error = e; }
    if (scratch) mach_vm_deallocate_kernel(map, scratch, scratch_size);
    if (directory) vnode_put(directory);
    /* An uncertain rename or sync is never followed by unlink or blind rollback. */
    zorn26PersonaTemplateResult = error;
    printf("K80 empty persona template result=%d renamed=%d (backup retained)\n", error, renamed);
    return error;
}
