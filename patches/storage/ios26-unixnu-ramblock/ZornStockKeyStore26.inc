/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Observe the existing service without collecting selectors or arguments. */
static unsigned zornStockKeyStoreState;

extern "C" unsigned
zorn26_stock_keystore_state()
{
	return __atomic_load_n(&zornStockKeyStoreState, __ATOMIC_RELAXED);
}

static void
zorn_stock_keystore_published()
{
	__atomic_fetch_or(&zornStockKeyStoreState, 1u, __ATOMIC_RELAXED);
}

static unsigned
zorn_stock_keystore_caller()
{
	char name[33];
	proc_selfname(name, sizeof(name));
	if (strcmp(name, "usermanagerd") == 0) {
		return 1u << 1;
	}
	if (strcmp(name, "keybagd") == 0) {
		return 1u << 3;
	}
	if (strcmp(name, "init_data_protection") == 0 || strcmp(name, "mkbinit") == 0) {
		return 1u << 5;
	}
	return 0;
}

static void
zorn_stock_keystore_observe(unsigned caller, bool unsupported = false)
{
	if (caller != 0) {
		__atomic_fetch_or(&zornStockKeyStoreState, unsupported ? caller << 1 : caller,
		    __ATOMIC_RELAXED);
	}
}
