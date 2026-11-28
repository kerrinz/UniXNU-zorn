/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Adapted from UniXNU-sheng 41168fa, keeping the port's existing bindfs mount policy. */

#ifdef ZORN_STOCK_APP_PERSISTENT_DATA
extern unsigned native_ufs_store_mode(void);
#else
extern bool zorn26_isolated_data_selected(void);
#endif
static int zorn26_stock_app_view_status = -1;
static int zorn26_stock_app_fileid_status = -1;

int
zorn26_stock_app_view_result(void)
{
	return __atomic_load_n(&zorn26_stock_app_view_status, __ATOMIC_ACQUIRE);
}

int
zorn26_stock_app_fileid_result(void)
{
	return __atomic_load_n(&zorn26_stock_app_fileid_status, __ATOMIC_ACQUIRE);
}

static int
zorn_stock_app_fileid(vnode_t vp, const char *expected, vfs_context_t ctx)
{
	struct vnode_attr attr;
	VATTR_INIT(&attr);
	VATTR_WANTED(&attr, va_fileid);
	int error = vnode_getattr(vp, &attr, ctx);
	if (error || !VATTR_IS_SUPPORTED(&attr, va_fileid)) {
		return error ? error : ENOTSUP;
	}
	mount_t mp = vnode_mount(vp);
	vnode_t recovered = NULLVP;
	error = vnode_getfromid(vfs_statfs(mp)->f_fsid.val[0], attr.va_fileid, ctx, 0, &recovered);
	if (!error) {
		char path[256];
		int length = sizeof(path);
		error = vnode_mount(recovered) == mp ? vn_getpath(recovered, path, &length) : EXDEV;
		if (!error && strcmp(path, expected) != 0) {
			error = ENOENT;
		}
		vnode_put(recovered);
	}
	return error;
}

static int
zorn_stock_app_mount(proc_t p, user_addr_t scratch, const char *source,
    const char *target, int flags, vfs_context_t ctx)
{
	vnode_t folder = NULLVP;
	int error = vnode_lookup(source, VNODE_LOOKUP_NOFOLLOW, &folder, ctx);
	if (!error) {
		if (vnode_vtype(folder) != VDIR || !vfs_isrdonly(vnode_mount(folder))) {
			error = EROFS;
		}
		vnode_put(folder);
	}
	if (error) {
		return error;
	}

	/* Keep the original PID 1 argument area free. This range fits a 4 KiB page. */
	const user_addr_t offset = scratch + 0x800;
	struct mount_args request = {
		.type = offset, .path = offset + 0x20,
		.flags = MNT_RDONLY | flags, .data = offset + 0x100,
	};
	int32_t result = 0;
	if ((error = copyout("bindfs", request.type, sizeof("bindfs"))) ||
	    (error = copyout(target, request.path, strlen(target) + 1)) ||
	    (error = copyout(source, request.data, strlen(source) + 1))) {
		return error;
	}
	return mount(p, &request, &result);
}

static void
zorn_stock_app_view(proc_t p, user_addr_t scratch)
{
	static const char *const witnesses[] = {
		"/Applications/Preferences.app/Info.plist",
		"/Applications/Calculator.app/Info.plist",
		"/Applications/Weather.app/Info.plist",
		"/Applications",
	};
#ifdef ZORN_STOCK_APP_PERSISTENT_DATA
	const bool selected = native_ufs_store_mode() == 2;
#else
	const bool selected = zorn26_isolated_data_selected();
#endif
	if (proc_pid(p) != 1 || !scratch || !selected) {
		return;
	}
	vfs_context_t ctx = vfs_context_current();
#ifdef ZORN_STOCK_APP_PER_BUNDLE
	int error = zorn_stock_app_mount(p, scratch, "/redwood/stock-staging-payloads/Calculator.app",
	    "/Applications/Calculator.app", 0, ctx);
	const int weather_error = zorn_stock_app_mount(p, scratch, "/redwood/stock-staging-payloads/Weather.app",
	    "/Applications/Weather.app", 0, ctx);
	if (!error) {
		error = weather_error;
	}
#else
	int error = zorn_stock_app_mount(p, scratch, "/redwood/stock-staging-payloads", "/Applications", MNT_UNION, ctx);
#endif
	if (error) {
		__atomic_store_n(&zorn26_stock_app_view_status, error, __ATOMIC_RELEASE);
		return;
	}
	int fileid_error = 0;
	for (size_t i = 0; i < sizeof(witnesses) / sizeof(witnesses[0]); ++i) {
		vnode_t folder = NULLVP;
		error = vnode_lookup(witnesses[i], VNODE_LOOKUP_NOFOLLOW, &folder, ctx);
		if (error) {
			__atomic_store_n(&zorn26_stock_app_view_status, error, __ATOMIC_RELEASE);
			return;
		}
		if (i && !fileid_error) {
			fileid_error = zorn_stock_app_fileid(folder, witnesses[i], ctx);
		}
		vnode_put(folder);
	}
	__atomic_store_n(&zorn26_stock_app_fileid_status, fileid_error, __ATOMIC_RELEASE);
	__atomic_store_n(&zorn26_stock_app_view_status, 0, __ATOMIC_RELEASE);
}
