/* Materialize upstream-patched libvulkan_freedreno.dylib into /private/var/zorn/gpu
 * and union-mount it over /System/Library/Extensions/NativeAdrenoMetal.bundle before
 * /sbin/launchd.ios starts, preserving NativeAdrenoMetal and _CodeSignature on rootfs. */
extern const unsigned char zorn_turnip_dylib_start[];
extern const unsigned char zorn_turnip_dylib_end[];
extern const char zorn_turnip_dylib_sha256[];

volatile int32_t zorn_turnip_mount_status = -1;

static int
zorn26_turnip_mkdir(proc_t p, user_addr_t scratch, const char *path)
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

static bool
zorn26_turnip_sha_matches(proc_t p, vfs_context_t ctx, const char *path, const char *expected, size_t expected_len)
{
	vnode_t vp = NULLVP;
	if (vnode_open(path, O_RDONLY | O_NOFOLLOW, 0, 0, &vp, ctx) != 0 || !vp)
		return false;
	char buf[80];
	if (expected_len >= sizeof(buf)) {
		(void)vnode_close(vp, FREAD, ctx);
		return false;
	}
	int resid = (int)expected_len;
	int err = vn_rdwr(UIO_READ, vp, buf, (int)expected_len, 0,
	    UIO_SYSSPACE, IO_NOAUTH, vfs_context_ucred(ctx), &resid, p);
	(void)vnode_close(vp, FREAD, ctx);
	return err == 0 && resid == 0 && memcmp(buf, expected, expected_len) == 0;
}

static int
zorn26_turnip_write_file(proc_t p, vfs_context_t ctx, const char *path,
    const unsigned char *data, size_t size, mode_t mode)
{
	vnode_t vp = NULLVP;
	int err = vnode_open(path, O_CREAT | O_TRUNC | O_NOFOLLOW | FWRITE, (int)mode, 0, &vp, ctx);
	if (err || !vp) return err ? err : EIO;
	off_t off = 0;
	while ((size_t)off < size) {
		size_t remain = size - (size_t)off;
		int chunk = (int)(remain > 262144u ? 262144u : remain);
		int resid = 0;
		err = vn_rdwr(UIO_WRITE, vp, (caddr_t)(uintptr_t)(data + (size_t)off), chunk, off,
		    UIO_SYSSPACE, IO_NOAUTH, vfs_context_ucred(ctx), &resid, p);
		if (err || resid != 0) {
			if (!err) err = EIO;
			break;
		}
		off += chunk;
	}
	if (!err) {
		struct vnode_attr va;
		VATTR_INIT(&va);
		VATTR_SET(&va, va_uid, 0);
		VATTR_SET(&va, va_gid, 0);
		VATTR_SET(&va, va_mode, mode);
		(void)vnode_setattr(vp, &va, ctx);
	}
	int cerr = vnode_close(vp, FWRITE, ctx);
	return err ? err : cerr;
}

static void
zorn26_turnip_overlay_prepare(proc_t p)
{
	vfs_context_t ctx = vfs_context_current();
	vm_map_t map = get_task_map(current_task());
	mach_vm_address_t scratch = 0;
	if (mach_vm_allocate_kernel(map, &scratch, PAGE_SIZE, VM_MAP_KERNEL_FLAGS_ANYWHERE()) != KERN_SUCCESS) {
		zorn_turnip_mount_status = -2;
		return;
	}
	int err = zorn26_turnip_mkdir(p, (user_addr_t)scratch, "/private/var/zorn");
	if (!err) err = zorn26_turnip_mkdir(p, (user_addr_t)scratch, "/private/var/zorn/gpu");
	if (err) {
		zorn_turnip_mount_status = 1000 + err;
		goto out;
	}
	static const char dylib_path[] = "/private/var/zorn/gpu/libvulkan_freedreno.dylib";
	static const char sha_path[] = "/private/var/zorn/gpu/.turnip-sha256";
	const size_t dylib_len = (size_t)(zorn_turnip_dylib_end - zorn_turnip_dylib_start);
	const size_t sha_len = strlen(zorn_turnip_dylib_sha256);
	vnode_t existing = NULLVP;
	bool need_write = !zorn26_turnip_sha_matches(p, ctx, sha_path, zorn_turnip_dylib_sha256, sha_len);
	if (!need_write) {
		if (vnode_open(dylib_path, O_RDONLY | O_NOFOLLOW, 0, 0, &existing, ctx) == 0 && existing) {
			(void)vnode_close(existing, FREAD, ctx);
		} else {
			need_write = true;
		}
	}
	if (need_write) {
		err = zorn26_turnip_write_file(p, ctx, dylib_path, zorn_turnip_dylib_start, dylib_len, 0755);
		if (!err) {
			err = zorn26_turnip_write_file(p, ctx, sha_path,
			    (const unsigned char *)zorn_turnip_dylib_sha256, sha_len, 0644);
		}
		if (err) {
			zorn_turnip_mount_status = 2000 + err;
			goto out;
		}
	}
	static const char fs_type[] = "bindfs";
	static const char target[] = "/System/Library/Extensions/NativeAdrenoMetal.bundle";
	static const char source[] = "/private/var/zorn/gpu";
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
		zorn_turnip_mount_status = 3000 + err;
		goto out;
	}
	err = mount(p, &req, &res);
	if (err) {
		zorn_turnip_mount_status = 4000 + err;
		goto out;
	}
	vnode_t check = NULLVP;
	err = vnode_lookup("/System/Library/Extensions/NativeAdrenoMetal.bundle/libvulkan_freedreno.dylib", 0, &check, ctx);
	if (!err && check) {
		vnode_put(check);
		zorn_turnip_mount_status = 0;
	} else {
		zorn_turnip_mount_status = 5000 + (err ? err : ENOENT);
	}
out:
	printf("K80 turnip overlay status=%d wrote=%d bytes=%zu\n", zorn_turnip_mount_status, need_write ? 1 : 0, dylib_len);
#ifdef ZORN_TURNIP_LOG_WIFI
	{
		extern void zorn_wifi_log_push(const char *line);
		char tmsg[96];
		snprintf(tmsg, sizeof(tmsg), "turnip overlay status=%d wrote=%d bytes=%zu",
		    zorn_turnip_mount_status, need_write ? 1 : 0, dylib_len);
		zorn_wifi_log_push(tmsg);
	}
#endif
	mach_vm_deallocate_kernel(map, scratch, PAGE_SIZE);
}
