/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Optional boot diagnostic. Records only public VFS results for usermanagerd. */

enum zorn_session_fs_operation {
	ZORN_SFS_PATH, ZORN_SFS_FD, ZORN_SFS_PATH64, ZORN_SFS_FD64,
};

enum zorn_session_fs_stage {
	ZORN_SFS_LOOKUP, ZORN_SFS_POLICY, ZORN_SFS_UPDATE, ZORN_SFS_COPYOUT, ZORN_SFS_LEGACY,
};

enum { ZORN_SFS_PER_GROUP = 4, ZORN_SFS_GROUPS = 4 };

struct zorn_session_fs_sample {
	const char *path;
	const char *type;
	const char *mount;
	unsigned operation;
	unsigned stage;
	int error;
	unsigned flags;
	unsigned ready;
};

static struct zorn_session_fs_sample zornSessionFs[ZORN_SFS_GROUPS][ZORN_SFS_PER_GROUP];
static unsigned zornSessionFsReserved[ZORN_SFS_GROUPS];

static const char *
zorn_session_fs_path(const char *path)
{
	static const char *const known[] = {
		"/", "/var", "/private/var", "/var/mobile", "/private/var/mobile",
		"/var/PersonaVolumes", "/private/var/PersonaVolumes",
		"/System/Volumes/Data", "/System/Volumes/Preboot", "/mnt1", "/mnt2",
	};
	for (unsigned i = 0; i < sizeof(known) / sizeof(known[0]); ++i) {
		if (!strcmp(path, known[i])) {
			return known[i];
		}
	}
	if (!*path) {
		return "empty-path";
	}
	if (!strncmp(path, "/private/var/PersonaVolumes/", sizeof("/private/var/PersonaVolumes/") - 1) ||
	    !strncmp(path, "/var/PersonaVolumes/", sizeof("/var/PersonaVolumes/") - 1)) {
		return "persona-volume-child";
	}
	if (!strncmp(path, "/dev/", sizeof("/dev/") - 1)) {
		return "device";
	}
	return "other";
}

static void
zorn_stock_session_fs_observe(unsigned operation, unsigned stage, int error,
    user_addr_t user_path, const struct statfs64 *result)
{
	const unsigned group = 2 * (operation == ZORN_SFS_FD || operation == ZORN_SFS_FD64) + (error != 0);
	unsigned slot = __atomic_load_n(&zornSessionFsReserved[group], __ATOMIC_RELAXED);
	if (slot >= ZORN_SFS_PER_GROUP) {
		return;
	}
	char actor[33];
	proc_selfname(actor, sizeof(actor));
	if (strcmp(actor, "usermanagerd")) {
		return;
	}

	char query[96];
	const char *path = "fd";
	if (operation == ZORN_SFS_PATH || operation == ZORN_SFS_PATH64) {
		vm_size_t copied = 0;
		const int status = copyinstr(user_path, query, sizeof(query), &copied);
		path = status || !copied ? "unavailable" : zorn_session_fs_path(query);
	}
	const char *type = "none";
	const char *mount = "none";
	unsigned flags = 0;
	if (result) {
		if (!strcmp(result->f_fstypename, "apfs")) {
			type = "apfs";
		} else if (!strcmp(result->f_fstypename, "hfs")) {
			type = "hfs";
		} else {
			type = "other";
		}
		mount = zorn_session_fs_path(result->f_mntonname);
		flags = result->f_flags;
	}
	while (slot < ZORN_SFS_PER_GROUP) {
		for (unsigned i = 0; i < slot; ++i) {
			const struct zorn_session_fs_sample *old = &zornSessionFs[group][i];
			if (__atomic_load_n(&old->ready, __ATOMIC_ACQUIRE) &&
			    old->operation == operation && old->stage == stage && old->error == error &&
			    old->flags == flags && !strcmp(old->path, path) &&
			    !strcmp(old->type, type) && !strcmp(old->mount, mount)) {
				return;
			}
		}
		if (__atomic_compare_exchange_n(&zornSessionFsReserved[group], &slot, slot + 1,
		    false, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
			struct zorn_session_fs_sample *sample = &zornSessionFs[group][slot];
			sample->path = path;
			sample->type = type;
			sample->mount = mount;
			sample->operation = operation;
			sample->stage = stage;
			sample->error = error;
			sample->flags = flags;
			__atomic_store_n(&sample->ready, 1, __ATOMIC_RELEASE);
			return;
		}
	}
}

static unsigned
zorn_session_fs_format(unsigned slot, unsigned transfer, bool field, char *line, unsigned capacity)
{
	static const char *const operation[] = { "statfs", "fstatfs", "statfs64", "fstatfs64" };
	static const char *const stage[] = { "lookup", "policy", "update", "copyout", "legacy" };
	const struct zorn_session_fs_sample *sample = &zornSessionFs[slot / ZORN_SFS_PER_GROUP][slot % ZORN_SFS_PER_GROUP];
	int bytes;
	if (__atomic_load_n(&sample->ready, __ATOMIC_ACQUIRE)) {
		if (field) {
			bytes = snprintf(line, capacity, ",sfs26%u=%u|%s|%s|%d|%s|%s|%s|%08x",
			    slot / ZORN_SFS_PER_GROUP, slot, operation[sample->operation], stage[sample->stage], sample->error,
			    sample->path, sample->type, sample->mount, sample->flags);
		} else {
			bytes = snprintf(line, capacity, "K80 SFS26 %u %u %s %s %d %s %s %s %08x\r\n",
			    transfer, slot, operation[sample->operation], stage[sample->stage], sample->error,
			    sample->path, sample->type, sample->mount, sample->flags);
		}
	} else {
		bytes = field ? snprintf(line, capacity, ",sfs26%u=%u|empty", slot / ZORN_SFS_PER_GROUP, slot)
		    : snprintf(line, capacity, "K80 SFS26 %u %u empty\r\n", transfer, slot);
	}
	return bytes > 0 && (unsigned)bytes < capacity ? (unsigned)bytes : 0;
}

unsigned
zorn26_stock_session_fs_line(unsigned transfer, unsigned lane, char *line, unsigned capacity)
{
	const unsigned slot = (transfer * ZORN_SFS_PER_GROUP + lane) % (ZORN_SFS_GROUPS * ZORN_SFS_PER_GROUP);
	return zorn_session_fs_format(slot, transfer, false, line, capacity);
}

unsigned
zorn26_stock_session_fs_fields(char *line, unsigned capacity)
{
	unsigned used = 0;
	for (unsigned group = 0; group < ZORN_SFS_GROUPS; ++group) {
		const unsigned bytes = zorn_session_fs_format(group * ZORN_SFS_PER_GROUP, 0,
		    true, line + used, capacity - used);
		if (!bytes) {
			if (used < capacity) {
				line[used] = '\0';
			}
			break;
		}
		used += bytes;
	}
	return used;
}
