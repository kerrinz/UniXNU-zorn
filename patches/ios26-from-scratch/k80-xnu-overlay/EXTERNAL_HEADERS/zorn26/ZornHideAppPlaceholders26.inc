/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef ZORN_HIDE_APP_PLACEHOLDERS_26_INC
#define ZORN_HIDE_APP_PLACEHOLDERS_26_INC

static bool
zorn_is_hidden_app_placeholder(vnode_t vp)
{
	if (!vp || !vnode_isdir(vp))
		return false;
	proc_t cp = current_proc();
	if (!cp || proc_pid(cp) <= 1)
		return false;
	vnode_t dvp = vnode_getparent(vp);
	if (!dvp)
		return false;
	const char *dname = vnode_getname(dvp);
	bool is_placeholder_dir = (dname && strcmp(dname, "AppPlaceholders") == 0);
	if (dname)
		vnode_putname(dname);
	vnode_put(dvp);
	if (!is_placeholder_dir)
		return false;
	const char *name = vnode_getname(vp);
	if (!name)
		return false;
	extern bool zorn26_app_placeholder_visible_this_boot(const char *name) __attribute__((weak_import));
	if (zorn26_app_placeholder_visible_this_boot && zorn26_app_placeholder_visible_this_boot(name)) {
		vnode_t mivp = NULLVP;
		if (vnode_lookup("/private/var/installd/Library/MobileInstallation/MigrationInfo.plist",
		    VNODE_LOOKUP_NOFOLLOW, &mivp, vfs_context_current()) == 0) {
			vnode_put(mivp);
		} else {
			vnode_putname(name);
			return false;
		}
	}
	char staged[256];
	int n = snprintf(staged, sizeof(staged), "/private/var/staged_system_apps/%s", name);
	vnode_putname(name);
	if (n <= 0 || n >= (int)sizeof(staged))
		return false;
	vnode_t svp = NULLVP;
	if (vnode_lookup(staged, VNODE_LOOKUP_NOFOLLOW, &svp, vfs_context_current()) == 0) {
		vnode_put(svp);
		return false;
	}
	return true;
}

static bool
zorn_should_spoof_apfs_fstype(const char *fstypename, const char *mntonname)
{
	if (!fstypename || !mntonname)
		return false;
	proc_t cp = current_proc();
	if (!cp || proc_pid(cp) <= 1)
		return false;
	const char *name = proc_best_name(cp);
	if (name && (strcmp(name, "mount_hfs") == 0 || strcmp(name, "fsck_hfs") == 0 ||
	    strcmp(name, "newfs_hfs") == 0))
		return false;
	return strcmp(fstypename, "hfs") == 0 &&
	       (strcmp(mntonname, "/") == 0 ||
		strcmp(mntonname, "/private/var") == 0 ||
		strcmp(mntonname, "/var") == 0 ||
		strcmp(mntonname, "/System/Volumes/Data") == 0);
}

static void
zorn_fixup_statfs_fstype(char *fstypename, size_t fstype_sz, const char *mntonname)
{
	if (zorn_should_spoof_apfs_fstype(fstypename, mntonname)) {
		strlcpy(fstypename, "apfs", fstype_sz);
	}
}

static const char *
zorn_attrlist_fstypename(const char *fstypename, const char *mntonname)
{
	return zorn_should_spoof_apfs_fstype(fstypename, mntonname) ? "apfs" : fstypename;
}

static void
zorn_fixup_usermanagerd_statfs64(struct statfs64 *sfs)
{
	if (!sfs)
		return;
	zorn_fixup_statfs_fstype(sfs->f_fstypename, sizeof(sfs->f_fstypename), sfs->f_mntonname);
}

#endif
