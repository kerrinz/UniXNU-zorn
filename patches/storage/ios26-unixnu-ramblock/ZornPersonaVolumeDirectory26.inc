/* Persistent Data is mounted and checked by PID 1 before launchd starts.
 * UniXNU/scripts/prepare-offline-data.py includes this empty directory. */
static int
prepare_persona_volume_directory(void)
{
	const char *path = "/private/var/PersonaVolumes";
	struct stat st;
	if (mkdir(path, 0755) != 0 && errno != EEXIST)
		return 0;
	return lstat(path, &st) == 0 && (st.st_mode & S_IFMT) == S_IFDIR &&
	    st.st_uid == 0 && st.st_gid == 0 && !(st.st_mode & 0022);
}
