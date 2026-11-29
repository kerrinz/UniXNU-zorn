/* Materialize ZornNullAudio.driver (<10% gain silent null-sink HAL) into
 * /private/var/zorn/audio and union-mount it over /System/Library/Audio/Plug-Ins/HAL
 * before /sbin/launchd.ios starts. No speaker or DSP hardware driver is loaded. */
#include "ZornNullAudioBundle26.h"

volatile int32_t zorn_null_audio_hal_status = -1;

static int
zorn26_hal_mkdir(proc_t p, user_addr_t scratch, const char *path)
{
	size_t len = strlen(path) + 1;
	if (len > 256) return ENAMETOOLONG;
	int err = copyout(path, scratch, len);
	if (err) return err;
	struct mkdir_args req = { .path = scratch, .mode = 0755 };
	int32_t res = 0;
	err = mkdir(p, &req, &res);
	return (err == EEXIST) ? 0 : err;
}

static int
zorn26_hal_write_file(proc_t p, vfs_context_t ctx, const char *path,
    const unsigned char *data, size_t size, mode_t mode)
{
	vnode_t vp = NULLVP;
	int err = vnode_open(path, O_CREAT | O_TRUNC | O_NOFOLLOW | FWRITE, (int)mode, 0, &vp, ctx);
	if (err || !vp) return err ? err : EIO;
	int resid = 0;
	err = vn_rdwr(UIO_WRITE, vp, (caddr_t)(uintptr_t)data, (int)size, 0,
	    UIO_SYSSPACE, IO_NOAUTH, vfs_context_ucred(ctx), &resid, p);
	struct vnode_attr va;
	VATTR_INIT(&va);
	VATTR_SET(&va, va_uid, 0);
	VATTR_SET(&va, va_gid, 0);
	VATTR_SET(&va, va_mode, mode);
	(void)vnode_setattr(vp, &va, ctx);
	(void)vnode_close(vp, FWRITE, ctx);
	return (err == 0 && resid == 0) ? 0 : (err ? err : EIO);
}

static void
zorn26_null_audio_hal_prepare(proc_t p)
{
	vfs_context_t ctx = vfs_context_current();
	vm_map_t map = get_task_map(current_task());
	mach_vm_address_t scratch = 0;
	if (mach_vm_allocate_kernel(map, &scratch, PAGE_SIZE, VM_MAP_KERNEL_FLAGS_ANYWHERE()) != KERN_SUCCESS) {
		zorn_null_audio_hal_status = -2;
		return;
	}
	int err = zorn26_hal_mkdir(p, (user_addr_t)scratch, "/private/var/zorn");
	if (!err) err = zorn26_hal_mkdir(p, (user_addr_t)scratch, "/private/var/zorn/audio");
	if (!err) err = zorn26_hal_mkdir(p, (user_addr_t)scratch, "/private/var/zorn/audio/ZornNullAudio.driver");
	if (!err) err = zorn26_hal_mkdir(p, (user_addr_t)scratch, "/private/var/zorn/audio/ZornNullAudio.driver/_CodeSignature");
	if (err) {
		zorn_null_audio_hal_status = 1000 + err;
		goto out;
	}
	err = zorn26_hal_write_file(p, ctx, "/private/var/zorn/audio/ZornNullAudio.driver/Info.plist",
	    zorn_null_audio_plist, sizeof(zorn_null_audio_plist), 0644);
	if (!err) {
		err = zorn26_hal_write_file(p, ctx, "/private/var/zorn/audio/ZornNullAudio.driver/_CodeSignature/CodeResources",
		    zorn_null_audio_coderes, sizeof(zorn_null_audio_coderes), 0644);
	}
	if (!err) {
		err = zorn26_hal_write_file(p, ctx, "/private/var/zorn/audio/ZornNullAudio.driver/ZornNullAudio",
		    zorn_null_audio_bin, sizeof(zorn_null_audio_bin), 0755);
	}
	if (err) {
		zorn_null_audio_hal_status = 2000 + err;
		goto out;
	}
	static const char fs_type[] = "bindfs";
	static const char target[] = "/System/Library/Audio/Plug-Ins/HAL";
	static const char source[] = "/private/var/zorn/audio";
	const user_addr_t off = (user_addr_t)scratch + 0x200;
	struct mount_args req = {
		.type = off,
		.path = off + 0x20,
		.flags = MNT_RDONLY | MNT_UNION,
		.data = off + 0x100,
	};
	int32_t res = 0;
	if ((err = copyout(fs_type, req.type, sizeof(fs_type))) ||
	    (err = copyout(target, req.path, sizeof(target))) ||
	    (err = copyout(source, req.data, sizeof(source)))) {
		zorn_null_audio_hal_status = 3000 + err;
		goto out;
	}
	err = mount(p, &req, &res);
	if (err) {
		zorn_null_audio_hal_status = 4000 + err;
		goto out;
	}
	vnode_t check = NULLVP;
	err = vnode_lookup("/System/Library/Audio/Plug-Ins/HAL/ZornNullAudio.driver/ZornNullAudio", 0, &check, ctx);
	if (!err && check) {
		vnode_put(check);
		zorn_null_audio_hal_status = 0;
	} else {
		zorn_null_audio_hal_status = 5000 + (err ? err : ENOENT);
	}
out:
	mach_vm_deallocate_kernel(map, scratch, PAGE_SIZE);
}
