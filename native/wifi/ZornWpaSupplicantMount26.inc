/* Materialize signed unixnu-wpa_supplicant + wpa_supplicant.conf into
 * /private/var/zorn/wifi and spawn it directly as a root daemon right before
 * /sbin/launchd.ios execs (once WCN7850 en0 + org.unixnu.wifi.control are ready). */
extern const unsigned char zorn_wpa_supplicant_start[];
extern const unsigned char zorn_wpa_supplicant_end[];
extern const unsigned char zorn_wifi_diag_start[];
extern const unsigned char zorn_wifi_diag_end[];
extern volatile uint32_t zorn_wifi_ready_for_supplicant;
extern void zorn_wifi_log_push(const char *line);

#include <sys/dirent.h>

volatile int32_t zorn_wpa_supplicant_stage_status = -1;
volatile int32_t zorn_wpa_supplicant_pid = -1;
volatile int32_t zorn_wifi_gestalt_unlink = -1;
volatile int32_t zorn_wifi_plist_err = -1;
char zorn_wifi_plist_dump[1024];
volatile int32_t zorn_wifi_plist_len = 0;
char zorn_wifi_nif_dump[256];
volatile int32_t zorn_wifi_nif_len = 0;

static int
zorn26_wifi_read_head(proc_t p, vfs_context_t ctx, const char *path, char *dst, int cap, int *out_len)
{
	vnode_t vp = NULLVP;
	int err = vnode_open(path, O_RDONLY | O_NOFOLLOW, 0, 0, &vp, ctx);
	if (err || !vp) { *out_len = 0; return err ? err : EIO; }
	int resid = cap;
	err = vn_rdwr(UIO_READ, vp, dst, cap, 0, UIO_SYSSPACE, IO_NOAUTH, vfs_context_ucred(ctx), &resid, p);
	(void)vnode_close(vp, FREAD, ctx);
	*out_len = err ? 0 : (cap - resid);
	return err;
}

static int
zorn26_wifi_mkdir(proc_t p, user_addr_t scratch, const char *path)
{
	size_t len = strlen(path) + 1;
	if (len > 256) return ENAMETOOLONG;
	int err = copyout(path, scratch, len);
	if (err) return err;
	struct mkdir_args req = { .path = scratch, .mode = 0777 };
	int32_t res = 0;
	err = mkdir(p, &req, &res);
	return (err == EEXIST) ? 0 : err;
}

static int
zorn26_wifi_write_file(proc_t p, vfs_context_t ctx, const char *path,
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
zorn26_wpa_supplicant_prepare(proc_t p)
{
	vfs_context_t ctx = vfs_context_current();
	vm_map_t map = get_task_map(current_task());
	mach_vm_address_t scratch = 0;
	if (mach_vm_allocate_kernel(map, &scratch, PAGE_SIZE, VM_MAP_KERNEL_FLAGS_ANYWHERE()) != KERN_SUCCESS) {
		zorn_wpa_supplicant_stage_status = -2;
		return;
	}
	{
		zorn_wifi_gestalt_unlink = 0;
		zorn_wifi_plist_err = 0;
		zorn_wifi_plist_len = 0;
		zorn_wifi_nif_len = 0;
		static char dbuf[8192];
		int dlen = 0;
		int rerr = zorn26_wifi_read_head(p, ctx, "/private/var/zorn/wifi/diag.txt", dbuf, (int)sizeof(dbuf) - 1, &dlen);
		if (rerr == 0 && dlen > 0) {
			dbuf[dlen] = '\0';
			char *cur = dbuf;
			while (*cur) {
				char *nl = cur;
				while (*nl && *nl != '\n') ++nl;
				char saved = *nl;
				*nl = '\0';
				if (*cur && (strncmp(cur, "ATT[", 4) == 0 || strncmp(cur, "CWF:", 4) == 0 ||
				    (strncmp(cur, "DUR[", 4) == 0 && !strnstr(cur, "sharingd", 140) && !strnstr(cur, "MONITORING", 140))))
					zorn_wifi_log_push(cur);
				if (!saved) break;
				cur = nl + 1;
			}
		} else {
			char msg[64];
			snprintf(msg, sizeof(msg), "DIAG_READ err=%d len=%d", rerr, dlen);
			zorn_wifi_log_push(msg);
		}
	}
	int err = zorn26_wifi_mkdir(p, (user_addr_t)scratch, "/private/var/zorn");
	if (!err) err = zorn26_wifi_mkdir(p, (user_addr_t)scratch, "/private/var/zorn/wifi");
	if (err) {
		zorn_wpa_supplicant_stage_status = 1000 + err;
		goto out;
	}
	const size_t bin_len = (size_t)(zorn_wpa_supplicant_end - zorn_wpa_supplicant_start);
	err = zorn26_wifi_write_file(p, ctx, "/private/var/zorn/wifi/unixnu-wpa_supplicant",
	    zorn_wpa_supplicant_start, bin_len, 0755);
	if (!err) {
		static const char kConf[] = "ap_scan=1\n";
		err = zorn26_wifi_write_file(p, ctx, "/private/var/zorn/wifi/wpa_supplicant.conf",
		    (const unsigned char *)kConf, sizeof(kConf) - 1, 0644);
	}
	if (err) {
		zorn_wpa_supplicant_stage_status = 2000 + err;
		goto out;
	}

	/* Wait up to 8 seconds for WCN7850 stage=4 (en0 + org.unixnu.wifi.control ready) */
	for (unsigned w = 0; w < 160 && !__atomic_load_n(&zorn_wifi_ready_for_supplicant, __ATOMIC_ACQUIRE); ++w) {
		delay_for_interval(50, NSEC_PER_MSEC);
	}
	if (!__atomic_load_n(&zorn_wifi_ready_for_supplicant, __ATOMIC_ACQUIRE)) {
		zorn_wpa_supplicant_stage_status = 3000;
		goto out;
	}

	/* Spawn /private/var/zorn/wifi/unixnu-wpa_supplicant -Dsheng -ien0 -c/private/var/zorn/wifi/wpa_supplicant.conf */
	{
		static const char kBin[] = "/private/var/zorn/wifi/unixnu-wpa_supplicant";
		static const char kArg1[] = "-Dsheng";
		static const char kArg2[] = "-ien0";
		static const char kArg3[] = "-c/private/var/zorn/wifi/wpa_supplicant.conf";
		const user_addr_t u_pid   = (user_addr_t)scratch + 0x000;
		const user_addr_t u_bin   = (user_addr_t)scratch + 0x040;
		const user_addr_t u_arg1  = (user_addr_t)scratch + 0x0c0;
		const user_addr_t u_arg2  = (user_addr_t)scratch + 0x0e0;
		const user_addr_t u_arg3  = (user_addr_t)scratch + 0x100;
		const user_addr_t u_argv  = (user_addr_t)scratch + 0x180;
		const user_addr_t u_envp  = (user_addr_t)scratch + 0x1c0;
		const user_addr_t u_ad    = (user_addr_t)scratch + 0x200;
		const uint64_t argv[5] = { u_bin, u_arg1, u_arg2, u_arg3, 0 };
		const uint64_t envp[1] = { 0 };
		struct _posix_spawn_args_desc ad;
		bzero(&ad, sizeof(ad));
		pid_t child_pid = 0;
		err = copyout(&child_pid, u_pid, sizeof(child_pid));
		if (!err) err = copyout(kBin, u_bin, sizeof(kBin));
		if (!err) err = copyout(kArg1, u_arg1, sizeof(kArg1));
		if (!err) err = copyout(kArg2, u_arg2, sizeof(kArg2));
		if (!err) err = copyout(kArg3, u_arg3, sizeof(kArg3));
		if (!err) err = copyout(argv, u_argv, sizeof(argv));
		if (!err) err = copyout(envp, u_envp, sizeof(envp));
		if (!err) err = copyout(&ad, u_ad, sizeof(ad));
		if (!err) {
			struct posix_spawn_args req = {
				.pid = u_pid,
				.path = u_bin,
				.adesc = u_ad,
				.argv = u_argv,
				.envp = u_envp,
			};
			int32_t res = 0;
			err = posix_spawn(p, &req, &res);
			if (!err) (void)copyin(u_pid, &child_pid, sizeof(child_pid));
			zorn_wpa_supplicant_pid = (int32_t)child_pid;
		}
		zorn_wpa_supplicant_stage_status = err ? (4000 + err) : 0;
	}
	{
		const size_t diag_len = (size_t)(zorn_wifi_diag_end - zorn_wifi_diag_start);
		(void)zorn26_wifi_write_file(p, ctx, "/private/var/zorn/wifi/zorn-wifi-diag",
		    zorn_wifi_diag_start, diag_len, 0755);
	}
out:
	mach_vm_deallocate(map, scratch, PAGE_SIZE);
}

static volatile uint32_t zorn_wifi_diag_spawned = 0;
static void
zorn26_wifi_diag_spawn_once(proc_t p)
{
	(void)p;
	return;
}
#if 0
static void
zorn26_wifi_diag_spawn_once_disabled(proc_t p)
{
	if (__atomic_exchange_n(&zorn_wifi_diag_spawned, 1u, __ATOMIC_ACQ_REL) != 0u) return;
	vm_map_t map = get_task_map(current_task());
	mach_vm_address_t scratch = 0;
	if (mach_vm_allocate_kernel(map, &scratch, PAGE_SIZE, VM_MAP_KERNEL_FLAGS_ANYWHERE()) != KERN_SUCCESS) return;
	static const char kDBin[] = "/private/var/zorn/wifi/zorn-wifi-diag";
	const user_addr_t u_pid  = (user_addr_t)scratch + 0x000;
	const user_addr_t u_bin  = (user_addr_t)scratch + 0x040;
	const user_addr_t u_argv = (user_addr_t)scratch + 0x180;
	const user_addr_t u_envp = (user_addr_t)scratch + 0x1c0;
	const user_addr_t u_ad   = (user_addr_t)scratch + 0x200;
	const uint64_t argv[2] = { u_bin, 0 };
	const uint64_t envp[1] = { 0 };
	struct _posix_spawn_args_desc ad;
	bzero(&ad, sizeof(ad));
	pid_t dpid = 0;
	int derr = copyout(&dpid, u_pid, sizeof(dpid));
	if (!derr) derr = copyout(kDBin, u_bin, sizeof(kDBin));
	if (!derr) derr = copyout(argv, u_argv, sizeof(argv));
	if (!derr) derr = copyout(envp, u_envp, sizeof(envp));
	if (!derr) derr = copyout(&ad, u_ad, sizeof(ad));
	if (!derr) {
		struct posix_spawn_args req = {
			.pid = u_pid, .path = u_bin, .adesc = u_ad, .argv = u_argv, .envp = u_envp,
		};
		int32_t res = 0;
		derr = posix_spawn(p, &req, &res);
		if (!derr) (void)copyin(u_pid, &dpid, sizeof(dpid));
	}
	char msg[64];
	snprintf(msg, sizeof(msg), "DIAG_SPAWN err=%d pid=%d", derr, (int)dpid);
	zorn_wifi_log_push(msg);
	mach_vm_deallocate(map, scratch, PAGE_SIZE);
}
#endif
