/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Copy backend from UniXNU 2ab05c11ae80e8b59dac2d312f627e78cacc0fca, zzy-staged-system-apps.patch.
 * K80 selects the 50 original 23G90 staged bundles already present in its read-only /Applications. */
/* The deletable system apps (Weather, Notes, Calendar, ...) ship in the OS volume's /private/var/staged_system_apps. A restore copies
 * them into the Data volume, where SystemAppMigrator installs them during the first-boot data migration; until then only the
 * placeholders in /System/Library/AppPlaceholders exist and the widgets of those apps stay blank. The owner Data mount hides the OS
 * directory, so with boot-arg sheng-staged-apps=1 it is copied once, through the vnode the Data mount covers, into Data's
 * /private/var/staged_system_apps before launchd starts. /private/var/db/.sheng-staged-apps marks a complete copy. Directories and
 * regular files only (the 21H461 set has nothing else), owned by mobile (uid and gid 501): installcoordinationd and the migration plugin,
 * which move and remove them, run as mobile.
 * Counters for the boot log: stage (1 copying, 2 copied, 3 copied before, -1 no
 * source, -2 out of memory), directories, files, MiB, failures and the last error. */
#include <sys/dirent.h>
#include "ZornWritableDataMount26.h"
#ifndef ZORN_NATIVE_STAGING_PAIR
static const char *const zorn26StagedBundles[] = {
    "AegirProxyApp.app",
    "AppStore.app",
    "AppleTV.app",
    "AppleVisionProApp.app",
    "Books.app",
    "Bridge.app",
    "Calculator.app",
    "Camera.app",
    "Compass.app",
    "Contacts.app",
    "EmojiPoster.app",
    "FaceTime.app",
    "Files.app",
    "FindMy.app",
    "Fitness.app",
    "Freeform.app",
    "Games.app",
    "GradientPoster.app",
    "Health.app",
    "Home.app",
    "Image Playground.app",
    "Journal.app",
    "KaleidoscopePosterApp.app",
    "Magnifier.app",
    "Maps.app",
    "Measure.app",
    "MobileCal.app",
    "MobileMail.app",
    "MobileNotes.app",
    "MobileSMS.app",
    "MobileSafari.app",
    "MobileStore.app",
    "MobileTimer.app",
    "Music.app",
    "News.app",
    "Passbook.app",
    "Passwords.app",
    "Photos.app",
    "Podcasts.app",
    "Preview.app",
    "PridePosterApp.app",
    "Reminders.app",
    "SequoiaTranslator.app",
    "Shortcuts.app",
    "Stocks.app",
    "Tips.app",
    "UnityPosterApp.app",
    "VoiceMemos.app",
    "Weather.app",
    "WeatherPosterApp.app",
};
static const char native_staged_apps_marker[] = "/private/var/db/.zorn26-staged-apps-23G90";
#else
// A retained-Data RAM control for the two target apps has its own completion marker.
static const char *const zorn26StagedBundles[] = {"Calculator.app", "Weather.app"};
static const char native_staged_apps_marker[] = "/private/var/db/.zorn26-staged-pair-23G90";
#endif

// The first-boot marker is valid only after every selected bundle directory was found.
enum { ZORN_STAGING_BUNDLE_COUNT = sizeof(zorn26StagedBundles) / sizeof(zorn26StagedBundles[0]) };
_Static_assert(ZORN_STAGING_BUNDLE_COUNT > 0 && ZORN_STAGING_BUNDLE_COUNT < 64, "staging mask width");

static uint64_t
zorn26_staging_bundle_bit(const char *name)
{
    for (unsigned i = 0; i < ZORN_STAGING_BUNDLE_COUNT; ++i) {
        if (!strcmp(name, zorn26StagedBundles[i])) return UINT64_C(1) << i;
    }
    return 0;
}

volatile int native_staged_apps_stage = 0;
volatile int native_staged_apps_dirs = 0;
volatile int native_staged_apps_files = 0;
volatile int native_staged_apps_mib = 0;
volatile int native_staged_apps_failed = 0;
volatile int native_staged_apps_error = 0;
static uint64_t native_staged_apps_bytes;
static uint64_t zorn26_installed_apps_mask = 0;
static uint64_t zorn26_staged_this_boot_mask = 0;
bool
zorn26_app_placeholder_visible_this_boot(const char *name)
{
	uint64_t mask = __atomic_load_n(&zorn26_staged_this_boot_mask, __ATOMIC_ACQUIRE);
	if (!mask || !name)
		return false;
	return (zorn26_staging_bundle_bit(name) & mask) != 0;
}
char native_staged_apps_path[96];   /* the file being copied, for the boot log */
#define NATIVE_STAGED_APPS_OWNER 501
static void
native_staged_apps_fail(int error)
{
	native_staged_apps_failed++;
	native_staged_apps_error = error;
}
static int
native_staged_apps_mkdir(proc_t p, user_addr_t scratch, const char *path)
{
	/* The scratch is one 4 KiB page; the mount arguments above end below 0xa00. */
	struct mkdir_args request = {.path = scratch + 0xa00, .mode = 0755};
	int32_t result = 0;
	int error = copyout(path, request.path, strlen(path) + 1);
	if (!error) {
		error = mkdir(p, &request, &result);
	}
	if (error && error != EEXIST) {
		return error;
	}
	vnode_t vp = NULLVP;
	error = vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, &vp, vfs_context_current());
	if (!error) {
		if (vnode_vtype(vp) != VDIR) {
			error = ENOTDIR;
		} else {
			struct vnode_attr va;
			VATTR_INIT(&va);
			VATTR_SET(&va, va_uid, NATIVE_STAGED_APPS_OWNER);
			VATTR_SET(&va, va_gid, NATIVE_STAGED_APPS_OWNER);
			error = vnode_setattr(vp, &va, vfs_context_current());
		}
		vnode_put(vp);
	}
	return error;
}
/* Reads to the end of the source rather than trusting a size: most of these files are compressed on the OS volume. */
static int
native_staged_apps_file(vnode_t source, const char *path, int mode, uint8_t *buffer, uint32_t chunk, vfs_context_t ctx)
{
	int error = VNOP_OPEN(source, FREAD, ctx);
	if (error) {
		return error;
	}
	vnode_t vp = NULLVP;
	size_t length = strlen(path);
	strlcpy(native_staged_apps_path, path + (length > sizeof(native_staged_apps_path) - 1 ? length - (sizeof(native_staged_apps_path) - 1) : 0),
	    sizeof(native_staged_apps_path));
	error = vnode_open(path, O_CREAT | O_TRUNC | FWRITE | O_NOFOLLOW, mode, 0, &vp, ctx);
	for (off_t at = 0; !error;) {
		int resid = 0;
		error = vn_rdwr(UIO_READ, source, (caddr_t)buffer, (int)chunk, at, UIO_SYSSPACE, IO_NOAUTH, vfs_context_ucred(ctx), &resid,
		    vfs_context_proc(ctx));
		int length = (int)chunk - resid;
		if (error || !length) {
			break;
		}
		error = vn_rdwr(UIO_WRITE, vp, (caddr_t)buffer, length, at, UIO_SYSSPACE, IO_NOAUTH | IO_UNIT, vfs_context_ucred(ctx), &resid,
		    vfs_context_proc(ctx));
		if (!error && resid) {
			error = EIO;
		}
		at += length;
		native_staged_apps_bytes += (uint64_t)length;
	}
	if (vp) {
		if (!error) {
			struct vnode_attr va;
			VATTR_INIT(&va);
			VATTR_SET(&va, va_mode, mode);
			VATTR_SET(&va, va_uid, NATIVE_STAGED_APPS_OWNER);
			VATTR_SET(&va, va_gid, NATIVE_STAGED_APPS_OWNER);
			error = vnode_setattr(vp, &va, ctx);
		}
		/* Each file goes to the medium before the next: without it the copy piled up dirty pages until it stalled (int-220). */
		if (!error) {
			error = VNOP_FSYNC(vp, MNT_WAIT, ctx);
		}
		int close_error = vnode_close(vp, FWRITE, ctx);
		if (!error) {
			error = close_error;
		}
	}
	VNOP_CLOSE(source, FREAD, ctx);
	return error;
}
/* Directories still to copy, as paths relative to the staged directory: the walk is iterative, because APFS operations need much of the
 * kernel stack and a recursion as deep as the app bundles overflowed it (int-221). */
struct native_staged_apps_pending {
	char *pool;
	uint32_t *at;
	uint32_t used, count;
};
#define NATIVE_STAGED_APPS_POOL (2 * 1024 * 1024)
#define NATIVE_STAGED_APPS_DIRS 16384
/* Copies the entries of DIR into the Data directory PATH (appending each name to PATH and cutting it off again) and queues its
 * subdirectories, whose source-relative paths start at REL inside PATH. */
static void
native_staged_apps_dir(proc_t p, user_addr_t scratch, vnode_t dir, char *path, size_t path_size, size_t rel,
    struct native_staged_apps_pending *pending, uint8_t *entries, uint32_t entries_size, uint8_t *buffer, uint32_t chunk, vfs_context_t ctx)
{
	size_t base = strlen(path);
	const bool root = base + 1 == rel;
	uint64_t directories = 0;
	int error = VNOP_OPEN(dir, FREAD, ctx);
	if (error) {
		native_staged_apps_fail(error);
		return;
	}
	off_t offset = 0;
	for (int eof = 0; !error && !eof;) {
		uio_t uio = uio_create(1, offset, UIO_SYSSPACE, UIO_READ);
		if (!uio) {
			error = ENOMEM;
			break;
		}
		uio_addiov(uio, CAST_USER_ADDR_T(entries), entries_size);
		int count = 0;
		error = vnode_readdir64(dir, uio, VNODE_READDIR_EXTENDED, &eof, &count, ctx);
		uint32_t filled = entries_size - (uint32_t)uio_resid(uio);
		offset = uio_offset(uio);
		uio_free(uio);
		if (error || !filled) {
			break;
		}
		for (uint32_t at = 0; at + offsetof(struct direntry, d_name) < filled;) {
			struct direntry *entry = (struct direntry *)(entries + at);
			if (!entry->d_reclen || at + entry->d_reclen > filled) {
				error = EINVAL;
				break;
			}
			at += entry->d_reclen;
			const char *name = entry->d_name;
			if (!entry->d_ino || !strcmp(name, ".") || !strcmp(name, "..")) {
				continue;
			}
			const uint64_t bit = root ? zorn26_staging_bundle_bit(name) : 0;
			if (root && !bit) continue;
			if (root && (bit & zorn26_installed_apps_mask)) {
				directories |= bit;
				continue;
			}
			if (base + 1 + strlen(name) >= path_size) {
				native_staged_apps_fail(ENAMETOOLONG);
				continue;
			}
			path[base] = '/';
			strlcpy(path + base + 1, name, path_size - base - 1);
			vnode_t child = NULLVP;
			int child_error = vnode_lookupat(name, VNODE_LOOKUP_NOFOLLOW | VNODE_LOOKUP_NOCROSSMOUNT, &child, ctx, dir);
			if (!child_error) {
				struct vnode_attr va;
				VATTR_INIT(&va);
				VATTR_WANTED(&va, va_mode);
				child_error = vnode_getattr(child, &va, ctx);
				int mode = VATTR_IS_SUPPORTED(&va, va_mode) ? (int)(va.va_mode & 0777) : 0644;
				if (child_error) {
				} else if (vnode_vtype(child) == VDIR) {
					if (root) {
						vnode_t existing = NULLVP;
						if (vnode_lookup(path, VNODE_LOOKUP_NOFOLLOW, &existing, ctx) == 0) {
							vnode_put(existing);
							__atomic_fetch_or(&zorn26_staged_this_boot_mask, bit, __ATOMIC_RELEASE);
							directories |= bit;
							vnode_put(child);
							path[base] = '\0';
							continue;
						}
					}
					child_error = native_staged_apps_mkdir(p, scratch, path);
					size_t length = strlen(path + rel) + 1;
					if (!child_error && (pending->count == NATIVE_STAGED_APPS_DIRS || NATIVE_STAGED_APPS_POOL - pending->used < length)) {
						child_error = ENOSPC;
					}
					if (!child_error) {
						memcpy(pending->pool + pending->used, path + rel, length);
						pending->at[pending->count++] = pending->used;
						pending->used += (uint32_t)length;
						native_staged_apps_dirs++;
						if (bit) __atomic_fetch_or(&zorn26_staged_this_boot_mask, bit, __ATOMIC_RELEASE);
						directories |= bit;
					}
				} else if (root) {
					child_error = ENOTDIR;
				} else if (vnode_vtype(child) == VREG) {
					child_error = native_staged_apps_file(child, path, mode, buffer, chunk, ctx);
					if (!child_error) {
						native_staged_apps_files++;
						native_staged_apps_mib = (int)(native_staged_apps_bytes >> 20);
					}
				} else {
					child_error = ENOTSUP;
				}
				vnode_put(child);
			}
			if (child_error) {
				native_staged_apps_fail(child_error);
			}
			path[base] = '\0';
		}
	}
	if (!error && root && !native_staged_apps_failed &&
	    directories != ((UINT64_C(1) << ZORN_STAGING_BUNDLE_COUNT) - 1)) error = ENOENT;
	if (error) {
		native_staged_apps_fail(error);
	}
	VNOP_CLOSE(dir, FREAD, ctx);
}
/* Copies the tree below SOURCE into the Data directory PATH, which exists. */
static void
native_staged_apps_walk(proc_t p, user_addr_t scratch, vnode_t source, char *path, size_t path_size, uint8_t *buffer, uint32_t chunk,
    vfs_context_t ctx)
{
	const uint32_t entries_size = 8192;
	struct native_staged_apps_pending pending = {
		.pool = kalloc_data(NATIVE_STAGED_APPS_POOL, Z_WAITOK),
		.at = kalloc_data(NATIVE_STAGED_APPS_DIRS * sizeof(uint32_t), Z_WAITOK),
	};
	uint8_t *entries = kalloc_data(entries_size, Z_WAITOK);
	size_t root = strlen(path);
	if (pending.pool && pending.at && entries) {
		native_staged_apps_dir(p, scratch, source, path, path_size, root + 1, &pending, entries, entries_size, buffer, chunk, ctx);
		while (pending.count) {
			const char *rel = pending.pool + pending.at[--pending.count];
			if (root + 1 + strlen(rel) >= path_size) {
				native_staged_apps_fail(ENAMETOOLONG);
				continue;
			}
			path[root] = '/';
			strlcpy(path + root + 1, rel, path_size - root - 1);
			vnode_t dir = NULLVP;
			int error = vnode_lookupat(rel, VNODE_LOOKUP_NOFOLLOW | VNODE_LOOKUP_NOCROSSMOUNT, &dir, ctx, source);
			if (!error) {
				native_staged_apps_dir(p, scratch, dir, path, path_size, root + 1, &pending, entries, entries_size, buffer, chunk, ctx);
				vnode_put(dir);
			} else {
				native_staged_apps_fail(error);
			}
			path[root] = '\0';
		}
	} else {
		native_staged_apps_fail(ENOMEM);
	}
	if (entries) {
		kfree_data(entries, entries_size);
	}
	if (pending.at) {
		kfree_data(pending.at, NATIVE_STAGED_APPS_DIRS * sizeof(uint32_t));
	}
	if (pending.pool) {
		kfree_data(pending.pool, NATIVE_STAGED_APPS_POOL);
	}
}

extern unsigned native_ufs_store_mode(void);
static bool zorn26NativeStagingAttempted;
static int zorn26NativeStagingResult = EIO;

static int
zorn26_finish_native_staging(int error, int success_stage)
{
    if (error && !native_staged_apps_failed)
        native_staged_apps_fail(error);
    zorn26NativeStagingResult = error;
    __atomic_store_n(&native_staged_apps_stage, error ? -1 : success_stage, __ATOMIC_RELEASE);
    return error;
}

/* PID 1 is the sole publisher. Commit the copied tree before creating the
 * receipt, then commit its directory entry before reporting stage 2. As in
 * XNU handle_sync_volume, release Data vnodes before the filesystem walk. */
static int
zorn26_commit_staged_apps(vfs_context_t ctx)
{
    vnode_t db = NULLVP;
    int error = vnode_lookup("/private/var/db", VNODE_LOOKUP_NOFOLLOW, &db, ctx);
    if (error) return error;
    mount_t mount = vnode_mount(db);
    if (vnode_vtype(db) != VDIR || !zorn26_writable_data_mount(mount)) {
        vnode_put(db);
        return EINVAL;
    }
    if (mount_iterref(mount, 0)) {
        vnode_put(db);
        return EBUSY;
    }
    vnode_put(db);
    int wait = MNT_WAIT;
#ifdef ZORN_RETAINED_APFS_DATA
    wait |= MNT_VOLUME;
#endif
    error = VFS_SYNC(mount, wait, ctx);
    if (!error) {
        vnode_t marker = NULLVP;
        error = vnode_open(native_staged_apps_marker, O_CREAT | O_EXCL | FWRITE | O_NOFOLLOW,
                           0644, 0, &marker, ctx);
        if (!error) {
            error = VNOP_FSYNC(marker, MNT_WAIT, ctx);
            int close_error = vnode_close(marker, FWRITE, ctx);
            if (!error) error = close_error;
        }
        if (!error) error = VFS_SYNC(mount, wait, ctx);
    }
    mount_iterdrop(mount);
    return error;
}

static uint64_t
zorn26_scan_installed_apps(vfs_context_t ctx)
{
    uint64_t mask = 0;
    vnode_t apps_dir = NULLVP;
    if (vnode_lookup("/private/var/containers/Bundle/Application", VNODE_LOOKUP_NOFOLLOW, &apps_dir, ctx) != 0)
        return 0;
    if (vnode_vtype(apps_dir) != VDIR || VNOP_OPEN(apps_dir, FREAD, ctx) != 0) {
        vnode_put(apps_dir);
        return 0;
    }
    const uint32_t buf_sz = 4096;
    uint8_t *outer = kalloc_data(buf_sz, Z_WAITOK);
    uint8_t *inner = kalloc_data(buf_sz, Z_WAITOK);
    if (outer && inner) {
        off_t off = 0;
        for (int eof = 0; !eof;) {
            uio_t uio = uio_create(1, off, UIO_SYSSPACE, UIO_READ);
            if (!uio) break;
            uio_addiov(uio, CAST_USER_ADDR_T(outer), buf_sz);
            int cnt = 0;
            int err = vnode_readdir64(apps_dir, uio, VNODE_READDIR_EXTENDED, &eof, &cnt, ctx);
            uint32_t filled = buf_sz - (uint32_t)uio_resid(uio);
            off = uio_offset(uio);
            uio_free(uio);
            if (err || !filled) break;
            for (uint32_t at = 0; at + offsetof(struct direntry, d_name) < filled;) {
                struct direntry *de = (struct direntry *)(outer + at);
                if (!de->d_reclen || at + de->d_reclen > filled) break;
                at += de->d_reclen;
                if (!de->d_ino || !strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
                vnode_t uuid_vp = NULLVP;
                if (vnode_lookupat(de->d_name, VNODE_LOOKUP_NOFOLLOW | VNODE_LOOKUP_NOCROSSMOUNT, &uuid_vp, ctx, apps_dir) != 0)
                    continue;
                if (vnode_vtype(uuid_vp) == VDIR && VNOP_OPEN(uuid_vp, FREAD, ctx) == 0) {
                    off_t ioff = 0;
                    for (int ieof = 0; !ieof;) {
                        uio_t iuio = uio_create(1, ioff, UIO_SYSSPACE, UIO_READ);
                        if (!iuio) break;
                        uio_addiov(iuio, CAST_USER_ADDR_T(inner), buf_sz);
                        int icnt = 0;
                        int ierr = vnode_readdir64(uuid_vp, iuio, VNODE_READDIR_EXTENDED, &ieof, &icnt, ctx);
                        uint32_t ifilled = buf_sz - (uint32_t)uio_resid(iuio);
                        ioff = uio_offset(iuio);
                        uio_free(iuio);
                        if (ierr || !ifilled) break;
                        for (uint32_t iat = 0; iat + offsetof(struct direntry, d_name) < ifilled;) {
                            struct direntry *ide = (struct direntry *)(inner + iat);
                            if (!ide->d_reclen || iat + ide->d_reclen > ifilled) break;
                            iat += ide->d_reclen;
                            if (!ide->d_ino || !strcmp(ide->d_name, ".") || !strcmp(ide->d_name, "..")) continue;
                            mask |= zorn26_staging_bundle_bit(ide->d_name);
                        }
                    }
                    VNOP_CLOSE(uuid_vp, FREAD, ctx);
                }
                vnode_put(uuid_vp);
            }
        }
    }
    if (inner) kfree_data(inner, buf_sz);
    if (outer) kfree_data(outer, buf_sz);
    VNOP_CLOSE(apps_dir, FREAD, ctx);
    vnode_put(apps_dir);
    return mask;
}

static void
zorn26_clean_dir_contents(proc_t p, user_addr_t scratch, const char *dir_path, int depth, vfs_context_t ctx)
{
    if (depth > 12) return;
    const uint32_t buf_sz = 4096;
    uint8_t *buf = kalloc_data(buf_sz, Z_WAITOK);
    char *child_path = kalloc_data(MAXPATHLEN, Z_WAITOK);
    if (!buf || !child_path) {
        if (child_path) kfree_data(child_path, MAXPATHLEN);
        if (buf) kfree_data(buf, buf_sz);
        return;
    }
    for (int pass = 0; pass < 4096; ++pass) {
        vnode_t dvp = NULLVP;
        if (vnode_lookup(dir_path, VNODE_LOOKUP_NOFOLLOW, &dvp, ctx) != 0) break;
        if (vnode_vtype(dvp) != VDIR || VNOP_OPEN(dvp, FREAD, ctx) != 0) {
            vnode_put(dvp);
            break;
        }
        uio_t uio = uio_create(1, 0, UIO_SYSSPACE, UIO_READ);
        uint32_t filled = 0;
        if (uio) {
            uio_addiov(uio, CAST_USER_ADDR_T(buf), buf_sz);
            int eof = 0, cnt = 0;
            int err = vnode_readdir64(dvp, uio, VNODE_READDIR_EXTENDED, &eof, &cnt, ctx);
            if (!err) filled = buf_sz - (uint32_t)uio_resid(uio);
            uio_free(uio);
        }
        VNOP_CLOSE(dvp, FREAD, ctx);
        vnode_put(dvp);
        int removed = 0;
        for (uint32_t at = 0; at + offsetof(struct direntry, d_name) < filled;) {
            struct direntry *de = (struct direntry *)(buf + at);
            if (!de->d_reclen || at + de->d_reclen > filled) break;
            at += de->d_reclen;
            if (!de->d_ino || !strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
            int n = snprintf(child_path, MAXPATHLEN, "%s/%s", dir_path, de->d_name);
            if (n <= 0 || n >= MAXPATHLEN) continue;
            if (de->d_type == DT_DIR) {
                zorn26_clean_dir_contents(p, scratch, child_path, depth + 1, ctx);
                if (copyout(child_path, scratch + 0xa00, (size_t)n + 1) == 0) {
                    struct rmdir_args req = {.path = scratch + 0xa00};
                    int32_t res = 0;
                    if (rmdir(p, &req, &res) == 0) removed++;
                }
            } else {
                if (copyout(child_path, scratch + 0xa00, (size_t)n + 1) == 0) {
                    struct unlink_args req = {.path = scratch + 0xa00};
                    int32_t res = 0;
                    if (unlink(p, &req, &res) == 0) removed++;
                }
            }
        }
        if (!removed) break;
    }
    kfree_data(child_path, MAXPATHLEN);
    kfree_data(buf, buf_sz);
}

static int
zorn26_native_staged_prepare(proc_t p)
{
    if (proc_pid(p) != 1 || native_ufs_store_mode() != 2)
        return EPERM;
    if (zorn26NativeStagingAttempted)
        return zorn26NativeStagingResult;
    zorn26NativeStagingAttempted = true;
    vfs_context_t ctx = vfs_context_current();
    vnode_t source = NULLVP, data = NULLVP, marker = NULLVP;
    int error = vnode_lookup("/private/var", VNODE_LOOKUP_NOFOLLOW, &data, ctx);
    if (error) return zorn26_finish_native_staging(error, 2);
    const bool writable_data = vnode_isvroot(data) && zorn26_writable_data_mount(vnode_mount(data));
    vnode_put(data);
    if (!writable_data) return zorn26_finish_native_staging(EROFS, 2);
    error = vnode_lookup(native_staged_apps_marker, VNODE_LOOKUP_NOFOLLOW, &marker, ctx);
    if (!error) {
        const bool complete = vnode_vtype(marker) == VREG;
        vnode_put(marker);
        return zorn26_finish_native_staging(complete ? 0 : EINVAL, 3);
    }
    if (error != ENOENT) return zorn26_finish_native_staging(error, 2);
    error = vnode_lookup("/Applications", VNODE_LOOKUP_NOFOLLOW, &source, ctx);
    if (error) return zorn26_finish_native_staging(error, 2);
    if (vnode_vtype(source) != VDIR || !vfs_isrdonly(vnode_mount(source))) {
        vnode_put(source);
        return zorn26_finish_native_staging(EROFS, 2);
    }
    vm_map_t map = current_map();
    mach_vm_address_t scratch = 0;
    const mach_vm_size_t scratch_size = vm_map_page_size(map);
    if (mach_vm_allocate_kernel(map, &scratch, scratch_size, VM_MAP_KERNEL_FLAGS_ANYWHERE()) != KERN_SUCCESS) {
        vnode_put(source);
        return zorn26_finish_native_staging(ENOMEM, 2);
    }
    const uint32_t chunk = 1024 * 1024;
    uint8_t *buffer = kalloc_data(chunk, Z_WAITOK);
    char *path = kalloc_data(MAXPATHLEN, Z_WAITOK);
    __atomic_store_n(&native_staged_apps_stage, 1, __ATOMIC_RELEASE);
    if (!buffer || !path) {
        error = ENOMEM;
    } else {
        zorn26_clean_dir_contents(p, scratch, "/private/var/db/diagnostics/Persist", 0, ctx);
        zorn26_clean_dir_contents(p, scratch, "/private/var/db/diagnostics/Special", 0, ctx);
        zorn26_clean_dir_contents(p, scratch, "/private/var/db/diagnostics/Signpost", 0, ctx);
        zorn26_installed_apps_mask = zorn26_scan_installed_apps(ctx);
        strlcpy(path, "/private/var/staged_system_apps", MAXPATHLEN);
        error = native_staged_apps_mkdir(p, scratch, path);
        if (!error) {
            zorn26_clean_dir_contents(p, scratch, path, 0, ctx);
            native_staged_apps_walk(p, scratch, source, path, MAXPATHLEN, buffer, chunk, ctx);
        }
        if (!error && native_staged_apps_failed)
            error = native_staged_apps_error;
        if (!error)
            error = zorn26_commit_staged_apps(ctx);
    }
    if (buffer) kfree_data(buffer, chunk);
    if (path) kfree_data(path, MAXPATHLEN);
    mach_vm_deallocate_kernel(map, scratch, scratch_size);
    vnode_put(source);
    zorn26_finish_native_staging(error, 2);
    printf("K80 native staged apps stage=%d files=%d MiB=%d failed=%d error=%d smask=0x%llx\n",
           native_staged_apps_stage, native_staged_apps_files, native_staged_apps_mib,
           native_staged_apps_failed, native_staged_apps_error,
           (unsigned long long)zorn26_staged_this_boot_mask);
    return error;
}
