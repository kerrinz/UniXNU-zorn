// SPDX-License-Identifier: BSD-2-Clause-Patent
// Record the original fcntl results without changing the signing decision.

enum {
    ZORN_STOCK_SIG_ADDED = 1u << 0,
    ZORN_STOCK_SIG_ADD_FAILED = 1u << 1,
    ZORN_STOCK_SIG_QUERY_MISSING = 1u << 2,
    ZORN_STOCK_SIG_QUERY_PLATFORM = 1u << 3,
    ZORN_STOCK_SIG_QUERY_OTHER = 1u << 4,
    ZORN_STOCK_SIG_ADDED_PLATFORM = 1u << 5,
};

static unsigned zornStockSignatureResults;

unsigned
zorn26_stock_signature_results(void)
{
    return __atomic_load_n(&zornStockSignatureResults, __ATOMIC_ACQUIRE);
}

static void
zorn_stock_signature_note(vnode_t vp, unsigned result)
{
    static const char *const files[] = { "Calculator", "Weather", "Preferences" };
    static const char *const paths[] = {
        "/Applications/Calculator.app/Calculator",
        "/Applications/Weather.app/Weather",
        "/Applications/Preferences.app/Preferences",
    };
    const char *name = vnode_getname(vp);
    if (!name) {
        return;
    }
    unsigned slot = 0;
    while (slot < sizeof(files) / sizeof(files[0]) && strcmp(name, files[slot]) != 0) {
        ++slot;
    }
    vnode_putname(name);
    if (slot == sizeof(files) / sizeof(files[0])) {
        return;
    }
    char actor[33];
    proc_selfname(actor, sizeof(actor));
    if (strcmp(actor, "lsd") != 0) {
        return;
    }
    char path[256];
    size_t length = sizeof(path);
    if (vn_getpath_ext(vp, NULL, path, &length, 0) == 0 && strcmp(path, paths[slot]) == 0) {
        __atomic_fetch_or(&zornStockSignatureResults, result << (slot * 8), __ATOMIC_RELEASE);
    }
}
