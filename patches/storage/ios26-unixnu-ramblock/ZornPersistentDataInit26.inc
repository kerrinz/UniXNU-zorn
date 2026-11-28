/* ABI from the selected XNU bsd/sweet_hfs/core/hfs_mount.h and bsd/sys/mount.h. */
struct zorn_hfs_mount_args {
	char *device;
	uint32_t uid, gid;
	uint16_t mask;
	uint32_t encoding;
	int32_t timezone_minuteswest, timezone_dsttime;
	int32_t flags, journal_tbuffer_size, journal_flags, journal_disable;
};

struct zorn_statfs64 {
	uint32_t block_size, io_size;
	uint64_t blocks, free, available, files, files_free;
	uint32_t fsid[2], owner, type, flags, subtype;
	char type_name[16], mounted_on[1024], mounted_from[1024];
	uint32_t extended_flags, reserved[7];
};

_Static_assert(sizeof(struct zorn_hfs_mount_args) == 48, "HFS mount arguments");
_Static_assert(__builtin_offsetof(struct zorn_hfs_mount_args, encoding) == 20, "HFS encoding offset");
_Static_assert(sizeof(struct zorn_statfs64) == 2168, "statfs64 buffer");

static int
mount_persistent_data(void)
{
	static const char mount_path[] = "/private/var";
#ifdef ZORN_RETAINED_APFS_DATA
	char path[64];
	const char *selector = "kern.zorn26_apfs_data_device";
#else
	char path[32];
	const char *selector = "kern.zorn26_data_device";
#endif
	struct stat device;
	int found = 0;
	for (unsigned attempt = 0; attempt < 240; ++attempt) {
		size_t size = sizeof(path);
		if (sysctlbyname(selector, path, &size, NULL, 0) == 0 &&
		    size > sizeof("/dev/disk") && size <= sizeof(path) && path[size - 1] == 0 &&
		    strncmp(path, "/dev/disk", 9) == 0 &&
		    lstat(path, &device) == 0 && (device.st_mode & S_IFMT) == S_IFBLK) {
			found = 1;
			break;
		}
		usleep(50000);
	}
	if (!found) {
		printf("K80 persistent Data media did not become ready\n");
		return 0;
	}
	static struct zorn_statfs64 fs;
	const int statfs64_syscall = 345;
#ifdef ZORN_RETAINED_APFS_DATA
	/* Writable Data payload from UniXNU's native_owner_data_prepare. */
	uint8_t args[0x150] = {0};
	const char *spec = path;
	const uint16_t mode = 1;
	const uint32_t anonymous_owner = 99;
	memcpy(args, &spec, sizeof(spec));
	memcpy(args + 16, &mode, sizeof(mode));
	memcpy(args + 0x144, &anonymous_owner, sizeof(anonymous_owner));
	memcpy(args + 0x148, &anonymous_owner, sizeof(anonymous_owner));
	if (mount("apfs", mount_path, 0, args) != 0) {
		printf("K80 retained APFS mount: %s\n", strerror(errno));
		return 0;
	}
	char mounted[sizeof(path)];
	size_t size = sizeof(mounted);
	if (sysctlbyname("kern.zorn26_apfs_data_mounted", mounted, &size, NULL, 0) != 0 ||
	    size != strlen(path) + 1 || memcmp(mounted, path, size) != 0)
		return 0;
	return mini_syscall(statfs64_syscall, (long)mount_path, (long)&fs, 0, 0, 0, 0) == 0 &&
	    !(fs.flags & MNT_RDONLY) && strcmp(fs.type_name, "apfs") == 0 &&
	    strcmp(fs.mounted_on, mount_path) == 0 && strcmp(fs.mounted_from, path) == 0;
#else
	struct zorn_hfs_mount_args args = {.device = path};
	const int nosuid_nodev = 0x08 | 0x10;
	if (mount("hfs", mount_path, nosuid_nodev, &args) != 0) {
		printf("K80 persistent HFSX mount: %s\n", strerror(errno));
		return 0;
	}
	const unsigned journaled_case_sensitive = 3;
	return mini_syscall(statfs64_syscall, (long)mount_path, (long)&fs, 0, 0, 0, 0) == 0 &&
	    !(fs.flags & MNT_RDONLY) && (fs.subtype & journaled_case_sensitive) == journaled_case_sensitive &&
	    strcmp(fs.type_name, "hfs") == 0 && strcmp(fs.mounted_on, mount_path) == 0 &&
	    strcmp(fs.mounted_from, path) == 0;
#endif
}

static const char data_stamp[] = "/private/var/.zorn26-template-v1";
static const char data_stamp_contents[] = "K80 23G90 Data v1\n";

static const char data_stamp_pending[] = "/private/var/.zorn26-template-v1.pending";

static int
sync_persistent_data_volume(void)
{
	/* Darwin fsctl(FSIOC_SYNC_VOLUME, FSCTL_SYNC_WAIT), bsd/sys/fsctl.h. */
	const int fsctl_syscall = 242;
	const unsigned long sync_volume = 0x80044101UL;
	uint32_t wait = 2;
	return mini_syscall(fsctl_syscall, (long)"/private/var", sync_volume,
	    (long)&wait, 0, 0, 0) == 0;
}

/* PID 1 is the only writer before launchd. A pending file is created only
 * after the initial template has been synced. A restart can finish publishing
 * it without copying preferences from the skeleton a second time. */
static int
publish_persistent_stamp(int fd)
{
	const size_t len = sizeof(data_stamp_contents) - 1;
	int ok = write(fd, data_stamp_contents, len) == (ssize_t)len && fsync(fd) == 0;
	if (close(fd) != 0 || !ok)
		return 0;
	/* XNU 12377 syscalls.master and sys/stdio.h, renameatx_np(RENAME_EXCL). */
	const int renameatx_syscall = 488, cwd = -2, exclusive = 4;
	if (mini_syscall(renameatx_syscall, cwd, (long)data_stamp_pending,
	    cwd, (long)data_stamp, exclusive, 0) != 0)
		return 0;
	/* Publish the catalog rename before allowing launchd to change preferences. */
	return sync_persistent_data_volume();
}

static int
persistent_template_status(void)
{
	struct stat st;
	const int file_missing = 2;
	const size_t len = sizeof(data_stamp_contents) - 1;
	const char *path = data_stamp;
	int pending = 0;
	if (lstat(path, &st) != 0) {
		if (errno != file_missing)
			return -1;
#ifdef ZORN_RETAINED_APFS_DATA
		return 0;
#else
		path = data_stamp_pending;
		if (lstat(path, &st) != 0)
			return errno == file_missing ? 0 : -1;
		pending = 1;
#endif
	}
	if ((st.st_mode & S_IFMT) != S_IFREG || st.st_uid != 0 ||
	    st.st_size < 0 || (size_t)st.st_size > len ||
	    (!pending && (size_t)st.st_size != len) ||
	    (pending && ((st.st_mode & 07777) != 0600 || st.st_nlink != 1 || st.st_gid != 0)))
		return -1;
	char value[sizeof(data_stamp_contents) - 1];
	int fd = open(path, pending ? O_RDWR : O_RDONLY, 0);
	if (fd < 0)
		return -1;
	const ssize_t size = read(fd, value, sizeof(value));
	if (size != st.st_size || memcmp(value, data_stamp_contents, (size_t)size) != 0) {
		close(fd);
		return -1;
	}
	if (!pending)
		return close(fd) == 0 ? 1 : -1;
	if (lseek(fd, 0, SEEK_SET) != 0) {
		close(fd);
		return -1;
	}
	return publish_persistent_stamp(fd) ? 1 : -1;
}

static int
commit_persistent_template(void)
{
	if (!sync_persistent_data_volume())
		return 0;
	int fd = open(data_stamp_pending, O_WRONLY | O_CREAT | O_EXCL, 0600);
	return fd >= 0 && publish_persistent_stamp(fd);
}

static int
existing_template_symlink(const char *target, const char *path)
{
	char observed[1024];
	const size_t size = strlen(target);
	return size < sizeof(observed) && readlink(path, observed, sizeof(observed)) == (ssize_t)size &&
	    memcmp(observed, target, size) == 0;
}
