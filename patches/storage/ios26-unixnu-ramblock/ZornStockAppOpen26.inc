/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Only records successful opens of selected stock bundle files. */

static unsigned zornStockAppOpens;

unsigned
zorn26_stock_app_opens(void)
{
	return __atomic_load_n(&zornStockAppOpens, __ATOMIC_ACQUIRE);
}

static void
zorn_stock_app_open(vnode_t vp)
{
	static const char *const witnesses[] = {
		"/Applications/Calculator.app/Info.plist",
		"/Applications/Calculator.app/Calculator",
		"/Applications/Weather.app/Info.plist",
		"/Applications/Weather.app/Weather",
		"/Applications/Preferences.app/Info.plist",
		"/Applications/Photos.app/Info.plist",
		"/System/Library/AppPlaceholders/Calculator.app/Info.plist",
		"/System/Library/AppPlaceholders/Weather.app/Info.plist",
	};
	char actor[33];
	proc_selfname(actor, sizeof(actor));
	unsigned shift;
	if (!strcmp(actor, "lsd")) {
		shift = 0;
	} else if (!strcmp(actor, "installd")) {
		shift = 8;
	} else {
		return;
	}
	const char *name = vnode_getname(vp);
	if (!name) {
		return;
	}
	const bool selected = !strcmp(name, "Info.plist") || !strcmp(name, "Calculator") || !strcmp(name, "Weather");
	vnode_putname(name);
	if (!selected) {
		return;
	}
	char path[256];
	size_t length = sizeof(path);
	if (vn_getpath_ext(vp, NULL, path, &length, 0)) {
		return;
	}
	for (size_t i = 0; i < sizeof(witnesses) / sizeof(witnesses[0]); ++i) {
		if (!strcmp(path, witnesses[i])) {
			__atomic_fetch_or(&zornStockAppOpens, 1u << (shift + i), __ATOMIC_RELEASE);
			return;
		}
	}
}
