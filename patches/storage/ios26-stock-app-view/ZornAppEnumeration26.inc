/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Passive /Applications directory observations; no changes to VFS results. */
#define ZORN_APP_ENUM_WORDS 9
#define ZORN_APP_ENUM_SLOTS 16
static unsigned zornAppEnumeration[ZORN_APP_ENUM_SLOTS][ZORN_APP_ENUM_WORDS];

/* step: 0=bulk return, 1=fallback lookup error, 2=fallback attributes error,
 * 3=getdirentries backend return. actor: 0=lsd, 1=installd,
 * 2=existing houji registrar, 3=other. Counts are independently atomic. */
void
zorn26_app_enumeration(vnode_t vp, unsigned step, int error,
    unsigned units, unsigned request, const char *entry)
{
    if (!vp || step >= 4) return;
    char path[96];
    int length = sizeof(path);
    if (vn_getpath(vp, path, &length) ||
        (strcmp(path, "/Applications") &&
         strcmp(path, "/redwood/stock-staging-payloads"))) return;
    const char *name = proc_best_name(current_proc());
    unsigned actor = !strcmp(name, "lsd") ? 0 :
        !strcmp(name, "installd") ? 1 :
        !strcmp(name, "houji-system-apps") ? 2 : 3;
    unsigned *row = zornAppEnumeration[actor * 4 + step];
    __atomic_fetch_add(&row[0], 1, __ATOMIC_RELAXED);
    if (error) {
        __atomic_fetch_add(&row[1], 1, __ATOMIC_RELAXED);
        unsigned empty = 0;
        __atomic_compare_exchange_n(&row[4], &empty, (unsigned)error, false,
                                    __ATOMIC_RELAXED, __ATOMIC_RELAXED);
    } else if (!units) {
        __atomic_fetch_add(&row[2], 1, __ATOMIC_RELAXED);
    }
    __atomic_fetch_add(&row[3], units, __ATOMIC_RELAXED);
    __atomic_fetch_or(&row[5], request, __ATOMIC_RELAXED);
    __atomic_fetch_or(&row[6], !strcmp(vfs_statfs(vnode_mount(vp))->f_fstypename,
                                      "bindfs") ? 1U : 2U, __ATOMIC_RELAXED);
    if (entry) {
        unsigned app = !strcmp(entry, "Calculator.app") ? 1 :
            !strcmp(entry, "Weather.app") ? 2 :
            !strcmp(entry, "Preferences.app") ? 4 : 8;
        __atomic_fetch_or(&row[7], app, __ATOMIC_RELAXED);
    }
    __atomic_store_n(&row[8], (unsigned)proc_pid(current_proc()), __ATOMIC_RELAXED);
}

unsigned
zorn26_app_enumeration_sample(unsigned index, unsigned *words)
{
    if (index >= ZORN_APP_ENUM_SLOTS || !words) return 0;
    for (unsigned i = 0; i < ZORN_APP_ENUM_WORDS; ++i)
        words[i] = __atomic_load_n(&zornAppEnumeration[index][i], __ATOMIC_RELAXED);
    return words[0] != 0;
}
