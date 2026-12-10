/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Observe SpringBoard, PosterBoard, and poster/wallpaper extension stdout/stderr over CDC. */
extern void zorn_wifi_log_push(const char *line) __attribute__((weak_import));

typedef struct {
	user_addr_t base;
	user_size_t size;
	char proc[24];
	unsigned valid;
} ZornWallpaperWrite26;

static int
zorn26_wp_contains(const char *haystack, const char *needle)
{
	size_t n = strlen(needle);
	for (const char *p = haystack; *p; ++p) {
		if (!strncmp(p, needle, n))
			return 1;
	}
	return 0;
}

static int
zorn26_wp_match(const char *name)
{
	return !strcmp(name, "SpringBoard") ||
	    !strcmp(name, "PosterBoard") ||
	    !strcmp(name, "audiomxd") ||
	    !strcmp(name, "mediaserverd") ||
	    !strcmp(name, "coreaudiod") ||
	    !strcmp(name, "backboardd") ||
	    zorn26_wp_contains(name, "Poster") ||
	    zorn26_wp_contains(name, "Wallpaper");
}

static void
zorn26_wp_prepare(int fd, uio_t uio, ZornWallpaperWrite26 *w)
{
	char name[32] = { 0 };
	user_addr_t base = 0;
	user_size_t size = 0;

	*w = (ZornWallpaperWrite26){ 0 };
	if ((fd != 1 && fd != 2) || !uio_isuserspace(uio))
		return;
	proc_selfname(name, sizeof(name));
	if (!zorn26_wp_match(name))
		return;
	if (uio_iovcnt(uio) < 1 || uio_getiov(uio, 0, &base, &size) || !base || !size)
		return;
	w->base = base;
	w->size = size;
	strlcpy(w->proc, name, sizeof(w->proc));
	w->valid = 1;
}

static void
zorn26_wp_finish(const ZornWallpaperWrite26 *w, user_ssize_t consumed, int error)
{
	static volatile int lock = 0;
	char raw[121];
	char line[152];
	size_t take;

	if (!w->valid || error || consumed <= 0 || !zorn_wifi_log_push)
		return;
	take = (size_t)consumed;
	if (take > (size_t)w->size)
		take = (size_t)w->size;
	if (take > sizeof(raw) - 1)
		take = sizeof(raw) - 1;
	if (!take || copyin(w->base, raw, take))
		return;
	raw[take] = '\0';
	for (size_t i = 0; i < take; ++i) {
		unsigned char c = (unsigned char)raw[i];
		if (c < 0x20 || c >= 0x7f)
			raw[i] = ' ';
	}
	while (take && raw[take - 1] == ' ')
		raw[--take] = '\0';
	if (!take)
		return;
	if (!strcmp(w->proc, "backboardd")) {
		static unsigned backboardd_count = 0;
		if (!zorn26_wp_contains(raw, "K80NM") &&
		    !zorn26_wp_contains(raw, "unrecognized selector") &&
		    !zorn26_wp_contains(raw, "NSException") &&
		    !zorn26_wp_contains(raw, "Terminating") &&
		    !zorn26_wp_contains(raw, "NativeAdreno") &&
		    !zorn26_wp_contains(raw, "Metal"))
			return;
		if (__atomic_load_n(&backboardd_count, __ATOMIC_RELAXED) >= 96 ||
		    __atomic_fetch_add(&backboardd_count, 1u, __ATOMIC_RELAXED) >= 96)
			return;
	}
	snprintf(line, sizeof(line), "PBLOG %s: %s", w->proc, raw);
	while (__atomic_test_and_set(&lock, __ATOMIC_ACQUIRE)) {}
	zorn_wifi_log_push(line);
	__atomic_clear(&lock, __ATOMIC_RELEASE);
}
