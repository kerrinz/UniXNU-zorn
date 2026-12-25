/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Pre-launchd Mav25 baseband firmware union-mount and CommCenter enablement.
 * Materializes embedded firmware (packaged outside git from the target IPSW)
 * under /private/var/zorn/baseband/Mav25 and mounts it over the read-only OS
 * standalone and preboot firmware paths before /sbin/launchd.ios executes. */
#include <pexpert/device_tree.h>
#include <sys/fcntl.h>
#include <sys/mount.h>
#include <sys/sysproto.h>
#include <sys/vnode.h>
#include <vm/vm_kern.h>

extern int coachz_baseband_enabled(void);

struct zorn26_bb_fw_file {
	const char *name;
	const unsigned char *start;
	const unsigned char *end;
};
extern const struct zorn26_bb_fw_file zorn_mav25_fw_files[];
extern const unsigned int zorn_mav25_fw_file_count;

#ifdef ZORN_BB_LOG_WIFI
extern void zorn_wifi_log_push(const char *line);
#endif

static int
zorn26_bb_mkdir(proc_t p, user_addr_t scratch, const char *path)
{
	size_t len = strlen(path) + 1;
	if (len > 256) {
		return ENAMETOOLONG;
	}
	int err = copyout(path, scratch, len);
	if (err) {
		return err;
	}
	struct mkdir_args req = { .path = scratch, .mode = 0755 };
	int32_t res = 0;
	err = mkdir(p, &req, &res);
	return (err == EEXIST) ? 0 : err;
}

static int
zorn26_bb_mkdirs(proc_t p, user_addr_t scratch, const char *path)
{
	char buf[256];
	size_t len = strlen(path);
	if (!len || len >= sizeof(buf)) {
		return ENAMETOOLONG;
	}
	memcpy(buf, path, len + 1);
	for (size_t i = 1; i < len; ++i) {
		if (buf[i] == '/') {
			buf[i] = '\0';
			int err = zorn26_bb_mkdir(p, scratch, buf);
			buf[i] = '/';
			if (err) {
				return err;
			}
		}
	}
	return zorn26_bb_mkdir(p, scratch, buf);
}

static int
zorn26_bb_write_file(proc_t p, vfs_context_t ctx, const char *path,
    const unsigned char *data, size_t size, mode_t mode)
{
	vnode_t vp = NULLVP;
	int err = vnode_open(path, O_CREAT | O_TRUNC | O_NOFOLLOW | FWRITE, (int)mode, 0, &vp, ctx);
	if (err || !vp) {
		return err ? err : EIO;
	}
	off_t off = 0;
	while ((size_t)off < size) {
		size_t remain = size - (size_t)off;
		int chunk = (int)(remain > 262144u ? 262144u : remain);
		int resid = 0;
		err = vn_rdwr(UIO_WRITE, vp, (caddr_t)(uintptr_t)(data + (size_t)off),
		    chunk, off, UIO_SYSSPACE, IO_NOAUTH, vfs_context_ucred(ctx), &resid, p);
		if (err || resid != 0) {
			if (!err) {
				err = EIO;
			}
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

static int
zorn26_bb_write_if_changed(proc_t p, user_addr_t scratch, vfs_context_t ctx,
    const char *path, const unsigned char *data, size_t size, mode_t mode,
    unsigned *written, unsigned *same)
{
	vnode_t vp = NULLVP;
	int err = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, &vp, ctx);
	if (err == 0 && vp) {
		struct vnode_attr va;
		VATTR_INIT(&va);
		VATTR_WANTED(&va, va_data_size);
		int gerr = vnode_getattr(vp, &va, ctx);
		vnode_put(vp);
		if (gerr == 0 && VATTR_IS_SUPPORTED(&va, va_data_size) && va.va_data_size == size) {
			if (same) {
				(*same)++;
			}
			return 0;
		}
		size_t plen = strlen(path) + 1;
		if (plen <= 256 && copyout(path, scratch, plen) == 0) {
			struct unlink_args ureq = { .path = scratch };
			int32_t ures = 0;
			(void)unlink(p, &ureq, &ures);
		}
	} else if (err != ENOENT) {
		return err;
	}
	err = zorn26_bb_write_file(p, ctx, path, data, size, mode);
	if (!err && written) {
		(*written)++;
	}
	return err;
}

static int
zorn26_bb_mount_union(proc_t p, user_addr_t scratch, const char *source, const char *target)
{
	static const char fs_type[] = "bindfs";
	size_t slen = strlen(source) + 1;
	size_t tlen = strlen(target) + 1;
	if (slen > 256 || tlen > 256) {
		return ENAMETOOLONG;
	}
	const user_addr_t u_type = scratch + 0x200;
	const user_addr_t u_target = scratch + 0x220;
	const user_addr_t u_source = scratch + 0x340;
	int err = copyout(fs_type, u_type, sizeof(fs_type));
	if (!err) {
		err = copyout(target, u_target, tlen);
	}
	if (!err) {
		err = copyout(source, u_source, slen);
	}
	if (err) {
		return err;
	}
	struct mount_args req = {
		.type = u_type,
		.path = u_target,
		.flags = MNT_RDONLY | MNT_UNION,
		.data = u_source,
	};
	int32_t res = 0;
	return mount(p, &req, &res);
}

static void
zorn26_baseband_prepare(proc_t p)
{
	int system_data = 0;
	if ((PE_parse_boot_argn("zmsys", &system_data, sizeof(system_data)) && system_data == 1) ||
	    !coachz_baseband_enabled()) {
		return;
	}
	vfs_context_t ctx = vfs_context_current();
	vm_map_t map = get_task_map(current_task());
	mach_vm_address_t scratch = 0;
	if (mach_vm_allocate_kernel(map, &scratch, PAGE_SIZE, VM_MAP_KERNEL_FLAGS_ANYWHERE()) != KERN_SUCCESS) {
		return;
	}

	/* Enable stock com.apple.CommCenter by replacing disabled.plist cleanly.
	 * Unlink first because HFSX vnode_open(O_TRUNC) can leave trailing bytes. */
	int dis_rc = 0;
	static const char dis_marker[] = "/private/var/.zorn26-disabled-jobs-v4";
	vnode_t mkvp = NULLVP;
	if (vnode_lookup(dis_marker, VNODE_LOOKUP_NOFOLLOW, &mkvp, ctx) == ENOENT) {
		static const char dis_plist[] = "/private/var/db/com.apple.xpc.launchd/disabled.plist";
		static const char dis_xml[] =
		    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
		    "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
		    "<plist version=\"1.0\">\n<dict>\n"
		    "\t<key>com.apple.bootpd</key><true/>\n"
		    "\t<key>com.apple.dhcp6d</key><true/>\n"
		    "\t<key>com.apple.ftp-proxy-embedded</key><false/>\n"
		    "\t<key>com.apple.watchdogd</key><true/>\n"
		    "\t<key>com.apple.bluetoothd</key><true/>\n"
		    "\t<key>com.apple.locationd</key><true/>\n"
		    "\t<key>com.apple.identityservicesd</key><true/>\n"
		    "\t<key>com.apple.security.cryptexd</key><true/>\n"
		    "\t<key>com.apple.syncdefaultsd</key><true/>\n"
		    "\t<key>com.apple.PerfPowerServices</key><true/>\n"
		    "\t<key>com.apple.fairplayd.H2</key><true/>\n"
		    "\t<key>com.apple.wifip2pd</key><true/>\n"
		    "\t<key>com.apple.prngseedd</key><true/>\n"
		    "</dict>\n</plist>\n";
		if (copyout(dis_plist, (user_addr_t)scratch, sizeof(dis_plist)) == 0) {
			struct unlink_args ureq = { .path = (user_addr_t)scratch };
			int32_t ures = 0;
			(void)unlink(p, &ureq, &ures);
		}
		dis_rc = zorn26_bb_write_file(p, ctx, dis_plist,
		    (const unsigned char *)dis_xml, sizeof(dis_xml) - 1, 0644);
		if (dis_rc == 0) {
			vnode_t nm = NULLVP;
			if (vnode_open(dis_marker, O_CREAT | O_EXCL | O_NOFOLLOW | FWRITE, 0644, 0, &nm, ctx) == 0 && nm) {
				(void)vnode_close(nm, FWRITE, ctx);
			}
		}
	} else if (mkvp) {
		vnode_put(mkvp);
	}

	/* Ensure CommCenter baseband data and FactoryData cache directories exist. */
	(void)zorn26_bb_mkdirs(p, (user_addr_t)scratch, "/private/var/wireless/baseband_data");
	(void)zorn26_bb_mkdirs(p, (user_addr_t)scratch, "/private/var/hardware/FactoryData/System/Library/Caches/com.apple.factorydata");

	/* Materialize minimal valid DER placeholders for cal.der/prov.der/pac.der/bbpac.der so
	 * BBUEUR25UpdateSource loads them directly without blocking on AMFDR/bbpv/bbpc. */
	static const char bbfs_dir[] = "/private/var/wireless/baseband_data/bbfs";
	static const unsigned char bbfs_der[] = { 0x30, 0x02, 0x05, 0x00 };
	static const char *const bbfs_files[] = {
		"/private/var/wireless/baseband_data/bbfs/cal.der",
		"/private/var/wireless/baseband_data/bbfs/prov.der",
		"/private/var/wireless/baseband_data/bbfs/pac.der",
		"/private/var/wireless/baseband_data/bbfs/bbpac.der",
	};
	int bbfs_rc = zorn26_bb_mkdirs(p, (user_addr_t)scratch, bbfs_dir);
	for (unsigned i = 0; i < sizeof(bbfs_files) / sizeof(bbfs_files[0]); ++i) {
		unsigned bw = 0, bs = 0;
		int err = zorn26_bb_write_if_changed(p, (user_addr_t)scratch, ctx, bbfs_files[i],
		    bbfs_der, sizeof(bbfs_der), 0644, &bw, &bs);
		if (err && !bbfs_rc) {
			bbfs_rc = err;
		}
	}

	/* Remove leftover com.apple.CommCenter private-logging plist to stop the
	 * mobile-helper-xpc storm while leaving abm/bb logs visible for Sahara/QMUX. */
	int cl_rc = 0;
	static const char cc_log_plist[] = "/private/var/preferences/Logging/Subsystems/com.apple.CommCenter.plist";
	if (copyout(cc_log_plist, (user_addr_t)scratch, sizeof(cc_log_plist)) == 0) {
		struct unlink_args ureq = { .path = (user_addr_t)scratch };
		int32_t ures = 0;
		cl_rc = unlink(p, &ureq, &ures);
		if (cl_rc == ENOENT) {
			cl_rc = 0;
		}
	}

	/* Materialize Mav25 firmware files. */
	static const char fw_dir[] = "/private/var/zorn/baseband/Mav25";
	int fw_rc = zorn26_bb_mkdirs(p, (user_addr_t)scratch, fw_dir);
	unsigned fw_written = 0, fw_same = 0;
	for (unsigned i = 0; !fw_rc && i < zorn_mav25_fw_file_count; ++i) {
		const struct zorn26_bb_fw_file *f = &zorn_mav25_fw_files[i];
		if (!f->name || !f->start || f->end < f->start) {
			fw_rc = EINVAL;
			break;
		}
		char fpath[256];
		int pn = snprintf(fpath, sizeof(fpath), "%s/%s", fw_dir, f->name);
		if (pn <= 0 || (size_t)pn >= sizeof(fpath)) {
			fw_rc = ENAMETOOLONG;
			break;
		}
		fw_rc = zorn26_bb_write_if_changed(p, (user_addr_t)scratch, ctx, fpath,
		    f->start, (size_t)(f->end - f->start), 0644, &fw_written, &fw_same);
	}

	/* Union-mount over /usr/standalone/firmware/Baseband/Mav25. */
	static const char standalone_src[] = "/private/var/zorn/baseband/standalone";
	static const char standalone_fw[] = "/usr/standalone/firmware";
	static const char standalone_m25[] = "/usr/standalone/firmware/Baseband/Mav25";
	int standalone_rc = fw_rc ? fw_rc :
	    zorn26_bb_mkdirs(p, (user_addr_t)scratch, "/private/var/zorn/baseband/standalone/Baseband/Mav25");
	if (!standalone_rc) {
		standalone_rc = zorn26_bb_mount_union(p, (user_addr_t)scratch, standalone_src, standalone_fw);
	}
	if (!standalone_rc) {
		standalone_rc = zorn26_bb_mount_union(p, (user_addr_t)scratch, fw_dir, standalone_m25);
	}
	if (!standalone_rc) {
		vnode_t check = NULLVP;
		standalone_rc = vnode_lookup("/usr/standalone/firmware/Baseband/Mav25/Info.plist", 0, &check, ctx);
		if (!standalone_rc && check) {
			vnode_put(check);
		}
	}

	/* If /chosen/boot-manifest-hash is present, also union-mount under /private/preboot/<HASH>. */
	int preboot_rc = ENOENT;
	int ap_rc = ENOENT;
	DTEntry chosen = NULL;
	const void *val = NULL;
	unsigned int val_len = 0;
	char hash[97];
	hash[0] = '\0';
	if (!fw_rc && SecureDTLookupEntry(NULL, "/chosen", &chosen) == kSuccess &&
	    SecureDTGetProperty(chosen, "boot-manifest-hash", &val, &val_len) == kSuccess &&
	    val && val_len > 0 && val_len <= 48) {
		for (unsigned i = 0; i < val_len; ++i) {
			snprintf(hash + 2 * i, 3, "%02X", ((const uint8_t *)val)[i]);
		}
		static const char preboot_src[] = "/private/var/zorn/baseband/preboot";
		static const char preboot_pt[] = "/private/preboot";
		static const unsigned char apticket_der[] = {
			0x30, 0x15,
			0x16, 0x04, 'I', 'M', '4', 'M',
			0x02, 0x01, 0x00,
			0x31, 0x0A,
			0x30, 0x08,
			0x16, 0x04, 'M', 'A', 'N', 'B',
			0x31, 0x00,
		};
		char entry[192], point[192], ap_dir[192], ap_src[224];
		snprintf(entry, sizeof(entry), "%s/%s/usr/local/standalone/firmware/Baseband/Mav25", preboot_src, hash);
		snprintf(point, sizeof(point), "%s/%s/usr/local/standalone/firmware/Baseband/Mav25", preboot_pt, hash);
		snprintf(ap_dir, sizeof(ap_dir), "%s/%s/System/Library/Caches", preboot_src, hash);
		snprintf(ap_src, sizeof(ap_src), "%s/apticket.der", ap_dir);
		ap_rc = zorn26_bb_mkdirs(p, (user_addr_t)scratch, ap_dir);
		if (!ap_rc) {
			unsigned ap_written = 0, ap_same = 0;
			ap_rc = zorn26_bb_write_if_changed(p, (user_addr_t)scratch, ctx, ap_src,
			    apticket_der, sizeof(apticket_der), 0644, &ap_written, &ap_same);
		}
		preboot_rc = zorn26_bb_mkdirs(p, (user_addr_t)scratch, entry);
		if (!preboot_rc) {
			preboot_rc = zorn26_bb_mount_union(p, (user_addr_t)scratch, preboot_src, preboot_pt);
		}
		if (!preboot_rc) {
			preboot_rc = zorn26_bb_mount_union(p, (user_addr_t)scratch, fw_dir, point);
		}
		if (!preboot_rc) {
			char check_path[224];
			snprintf(check_path, sizeof(check_path), "%s/Info.plist", point);
			vnode_t check = NULLVP;
			preboot_rc = vnode_lookup(check_path, 0, &check, ctx);
			if (!preboot_rc && check) {
				vnode_put(check);
			}
			char ap_check_path[224];
			snprintf(ap_check_path, sizeof(ap_check_path), "%s/%s/System/Library/Caches/apticket.der", preboot_pt, hash);
			vnode_t ap_check = NULLVP;
			ap_rc = vnode_lookup(ap_check_path, 0, &ap_check, ctx);
			if (!ap_rc && ap_check) {
				vnode_put(ap_check);
			}
		}
	}

	mach_vm_deallocate_kernel(map, scratch, PAGE_SIZE);

	char msg[176];
	snprintf(msg, sizeof(msg),
	    "K80 BB mount: dis=%d fw=%d w=%u s=%u st=%d pb=%d ap=%d cl=%d bbfs=%d h=%u",
	    dis_rc, fw_rc, fw_written, fw_same, standalone_rc, preboot_rc, ap_rc, cl_rc, bbfs_rc, val_len);
	printf("%s\n", msg);
#ifdef ZORN_BB_LOG_WIFI
	zorn_wifi_log_push(msg);
#endif
}
