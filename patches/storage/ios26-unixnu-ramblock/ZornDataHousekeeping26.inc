/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Pre-launchd /private/var disk-space housekeeping for K80 iOS 26 Data.
 * Prevents 4 GiB HFSX ENOSPC crashes (e.g. SpringBoard PosterFoundation
 * EXC_BREAKPOINT/SIGTRAP resprings) without resetting Data or touching user
 * apps or preferences. Runs only during PID 1 /sbin/launchd.ios exec. */
#include <sys/dirent.h>
#include <sys/fcntl.h>
#include <sys/mount.h>
#include "ZornWritableDataMount26.h"
#include <sys/sysproto.h>
#include <sys/vnode.h>
#include <vm/vm_kern.h>

#ifdef ZORN_HK_LOG_WIFI
extern void zorn_wifi_log_push(const char *line);
#endif

static int
zorn26_hk_ends_with(const char *s, const char *suf)
{
	if (!s || !suf) {
		return 0;
	}
	size_t slen = strlen(s);
	size_t suflen = strlen(suf);
	if (slen < suflen) {
		return 0;
	}
	return strcmp(s + slen - suflen, suf) == 0;
}

static int
zorn26_hk_entry_matches(const struct direntry *de, uint32_t max_len,
    const char *suf1, const char *suf2, char out_name[256])
{
	if (!de->d_ino || de->d_type != DT_REG) {
		return 0;
	}
	if (offsetof(struct direntry, d_name) >= max_len) {
		return 0;
	}
	uint32_t avail = max_len - (uint32_t)offsetof(struct direntry, d_name);
	uint32_t nlen = de->d_namlen;
	if (!nlen || nlen >= 256 || nlen >= avail) {
		return 0;
	}
	memcpy(out_name, de->d_name, nlen);
	out_name[nlen] = '\0';
	if (strlen(out_name) != nlen || strchr(out_name, '/') ||
	    !strcmp(out_name, ".") || !strcmp(out_name, "..")) {
		return 0;
	}
	if (zorn26_hk_ends_with(out_name, suf1) ||
	    (suf2 && zorn26_hk_ends_with(out_name, suf2))) {
		return 1;
	}
	return 0;
}

/* HFSX catalog IDs keep increasing even when the phone clock goes back
 * to 1970. Retain a separate window of UI/telephony reports so a noisy
 * service cannot immediately evict the crash that brought us here. */
struct zorn26_hk_recent {
	uint64_t id[64];
};

static void
zorn26_hk_remember(struct zorn26_hk_recent *recent, unsigned keep, uint64_t id)
{
	for (unsigned i = 0; i < keep && id; ++i) {
		if (id > recent->id[i]) {
			uint64_t displaced = recent->id[i];
			recent->id[i] = id;
			id = displaced;
		}
	}
}

static int
zorn26_hk_critical(const char *name)
{
	if (*name == '.') {
		++name;
	}
	return !strncmp(name, "SpringBoard-", 12) || !strncmp(name, "backboardd-", 11) ||
	    !strncmp(name, "PosterBoard-", 12) || !strncmp(name, "CommCenter-", 11) ||
	    !strncmp(name, "SBRendererService-", 18);
}

static int
zorn26_hk_available(vfs_context_t ctx, uint64_t *mib)
{
	vnode_t root = NULLVP;
	if (vnode_lookup("/private/var", VNODE_LOOKUP_NOFOLLOW, &root, ctx) || !root) {
		return 0;
	}
	mount_t mp = vnode_mount(root);
	struct vfs_attr va = {};
	VFSATTR_INIT(&va);
	VFSATTR_WANTED(&va, f_bsize);
	VFSATTR_WANTED(&va, f_bavail);
	int ok = vnode_isvroot(root) && zorn26_writable_data_mount(mp) &&
	    !strcmp(vfs_statfs(mp)->f_fstypename, "hfs") &&
	    !vfs_getattr(mp, &va, ctx) && VFSATTR_IS_SUPPORTED(&va, f_bsize) &&
	    VFSATTR_IS_SUPPORTED(&va, f_bavail) && va.f_bsize == 4096;
	if (ok) {
		*mib = va.f_bavail / 256u;
	}
	vnode_put(root);
	return ok;
}

static unsigned
zorn26_hk_prune_dir(proc_t p, vfs_context_t ctx, user_addr_t scratch,
    const char *dir_path, const char *suf1, const char *suf2,
    unsigned min_trigger_count, unsigned keep)
{
	struct zorn26_hk_recent recent = {}, critical = {};
	if (!keep || keep > 64) {
		return 0;
	}
	const uint32_t buf_sz = 4096;
	const unsigned batch_cap = 128;
	const unsigned max_passes = 128;
	uint8_t *buf = kalloc_data(buf_sz, Z_WAITOK);
	if (!buf) {
		return 0;
	}

	/* First pass: count matching regular files before deleting anything. */
	vnode_t dir = NULLVP;
	unsigned matched = 0;
	if (vnode_lookup(dir_path, VNODE_LOOKUP_NOFOLLOW, &dir, ctx) == 0 && dir) {
		if (vnode_vtype(dir) == VDIR && zorn26_writable_data_mount(vnode_mount(dir)) &&
		    VNOP_OPEN(dir, FREAD, ctx) == 0) {
			off_t off = 0;
			int err = 0;
			for (int eof = 0; !err && !eof;) {
				uio_t uio = uio_create(1, off, UIO_SYSSPACE, UIO_READ);
				if (!uio) {
					break;
				}
				uio_addiov(uio, CAST_USER_ADDR_T(buf), buf_sz);
				int cnt = 0;
				err = vnode_readdir64(dir, uio, VNODE_READDIR_EXTENDED, &eof, &cnt, ctx);
				uint32_t filled = buf_sz - (uint32_t)uio_resid(uio);
				off = uio_offset(uio);
				uio_free(uio);
				if (err || !filled) {
					break;
				}
				for (uint32_t at = 0; at + offsetof(struct direntry, d_name) < filled;) {
					struct direntry *de = (struct direntry *)(buf + at);
					if (!de->d_reclen || at + de->d_reclen > filled) {
						err = EINVAL;
						break;
					}
					char name[256];
					if (zorn26_hk_entry_matches(de, de->d_reclen, suf1, suf2, name)) {
						++matched;
						zorn26_hk_remember(&recent, keep, de->d_ino);
						if (zorn26_hk_critical(name)) {
							zorn26_hk_remember(&critical, 16, de->d_ino);
						}
					}
					at += de->d_reclen;
				}
			}
			VNOP_CLOSE(dir, FREAD, ctx);
		}
		vnode_put(dir);
	}

	if (matched < min_trigger_count) {
		kfree_data(buf, buf_sz);
		return 0;
	}

	const vm_size_t batch_bytes = (vm_size_t)batch_cap * 256u;
	char (*batch)[256] = kalloc_data(batch_bytes, Z_WAITOK);
	if (!batch) {
		kfree_data(buf, buf_sz);
		return 0;
	}

	unsigned total_unlinked = 0;
	for (unsigned pass = 0; pass < max_passes; ++pass) {
		unsigned n = 0;
		dir = NULLVP;
		if (vnode_lookup(dir_path, VNODE_LOOKUP_NOFOLLOW, &dir, ctx) != 0 || !dir) {
			break;
		}
		if (vnode_vtype(dir) == VDIR && zorn26_writable_data_mount(vnode_mount(dir)) &&
		    VNOP_OPEN(dir, FREAD, ctx) == 0) {
			off_t off = 0;
			int err = 0;
			for (int eof = 0; !err && !eof && n < batch_cap;) {
				uio_t uio = uio_create(1, off, UIO_SYSSPACE, UIO_READ);
				if (!uio) {
					break;
				}
				uio_addiov(uio, CAST_USER_ADDR_T(buf), buf_sz);
				int cnt = 0;
				err = vnode_readdir64(dir, uio, VNODE_READDIR_EXTENDED, &eof, &cnt, ctx);
				uint32_t filled = buf_sz - (uint32_t)uio_resid(uio);
				off = uio_offset(uio);
				uio_free(uio);
				if (err || !filled) {
					break;
				}
				for (uint32_t at = 0; at + offsetof(struct direntry, d_name) < filled && n < batch_cap;) {
					struct direntry *de = (struct direntry *)(buf + at);
					if (!de->d_reclen || at + de->d_reclen > filled) {
						err = EINVAL;
						break;
					}
					if (de->d_ino < recent.id[keep - 1] &&
					    zorn26_hk_entry_matches(de, de->d_reclen, suf1, suf2, batch[n]) &&
					    (!zorn26_hk_critical(batch[n]) || de->d_ino < critical.id[15])) {
						++n;
					}
					at += de->d_reclen;
				}
			}
			VNOP_CLOSE(dir, FREAD, ctx);
		}
		vnode_put(dir);

		if (n == 0) {
			break;
		}
		unsigned unlinked_this_pass = 0;
		for (unsigned i = 0; i < n; ++i) {
			char full[512];
			int flen = snprintf(full, sizeof(full), "%s/%s", dir_path, batch[i]);
			if (flen <= 0 || (size_t)flen >= sizeof(full)) {
				continue;
			}
			if (copyout(full, scratch, (size_t)flen + 1) == 0) {
				struct unlink_args req = { .path = scratch };
				int32_t res = 0;
				if (unlink(p, &req, &res) == 0) {
					++unlinked_this_pass;
					++total_unlinked;
				}
			}
		}
		if (unlinked_this_pass == 0) {
			break;
		}
	}

	kfree_data(batch, batch_bytes);
	kfree_data(buf, buf_sz);
	return total_unlinked;
}

static void
zorn26_data_housekeeping(proc_t p)
{
	vfs_context_t ctx = vfs_context_current();
	uint64_t before = 0, after = 0;
	if (!zorn26_hk_available(ctx, &before) || before >= 512) {
		return;
	}
	vm_map_t map = get_task_map(current_task());
	mach_vm_address_t scratch = 0;
	if (mach_vm_allocate_kernel(map, &scratch, PAGE_SIZE, VM_MAP_KERNEL_FLAGS_ANYWHERE()) != KERN_SUCCESS) {
		return;
	}

	unsigned crash = zorn26_hk_prune_dir(p, ctx, (user_addr_t)scratch,
	    "/private/var/mobile/Library/Logs/CrashReporter", ".ips", ".ips.synced", 128, 64);
	/* osanalytics keeps a second copy beyond CrashReporter rotation. */
	unsigned reports = zorn26_hk_prune_dir(p, ctx, (user_addr_t)scratch,
	    "/private/var/containers/Shared/SystemGroup/systemgroup.com.apple.osanalytics/DiagnosticReports",
	    ".ips", ".ips.synced", 128, 64);
	unsigned stats = zorn26_hk_prune_dir(p, ctx, (user_addr_t)scratch,
	    "/private/var/db/systemstats", ".microstackshots.bootinfo.gz", NULL, 32, 8);
	unsigned persist = zorn26_hk_prune_dir(p, ctx, (user_addr_t)scratch,
	    "/private/var/db/diagnostics/Persist", ".tracev3", NULL, 4, 2);
	unsigned special = zorn26_hk_prune_dir(p, ctx, (user_addr_t)scratch,
	    "/private/var/db/diagnostics/Special", ".tracev3", NULL, 8, 2);
	unsigned extra = 0;
	static const char wifi_log[] = "/private/var/logs/wifimanager.log";
	if (copyout(wifi_log, (user_addr_t)scratch, sizeof(wifi_log)) == 0) {
		struct unlink_args req = { .path = (user_addr_t)scratch };
		int32_t res = 0;
		if (unlink(p, &req, &res) == 0) {
			++extra;
		}
	}

	mach_vm_deallocate_kernel(map, scratch, PAGE_SIZE);

	(void)zorn26_hk_available(ctx, &after);
	char msg[128];
	snprintf(msg, sizeof(msg),
	    "K80 DATA freeMiB=%llu->%llu crash=%u reports=%u stats=%u persist=%u special=%u extra=%u",
	    before, after, crash, reports, stats, persist, special, extra);
	printf("%s\n", msg);
#ifdef ZORN_HK_LOG_WIFI
	zorn_wifi_log_push(msg);
#endif
}
