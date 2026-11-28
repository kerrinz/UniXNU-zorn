/* Only the original successful allocations and the first reaped initializer
 * are reported. The low 16 bits of the wait observation use wait4 encoding. */
static unsigned zornPersonaWait;
static unsigned zornPersonaTypes;
static unsigned zornPersonaPathTypes;

void
zorn26_stock_persona_reaped(unsigned status)
{
	unsigned empty = 0;
	__atomic_compare_exchange_n(&zornPersonaWait, &empty, 0x10000 | (status & 0xffff),
	    false, __ATOMIC_RELAXED, __ATOMIC_RELAXED);
}

static void
zorn_stock_persona_allocated(unsigned type, bool has_path)
{
	if (!type || type > PERSONA_TYPE_MAX || type >= 32)
		return;
	char actor[33];
	proc_selfname(actor, sizeof(actor));
	if (strcmp(actor, "usermanagerd") != 0)
		return;
	__atomic_fetch_or(&zornPersonaTypes, 1u << type, __ATOMIC_RELAXED);
	if (has_path)
		__atomic_fetch_or(&zornPersonaPathTypes, 1u << type, __ATOMIC_RELAXED);
}

unsigned
zorn26_stock_persona_boot_field(unsigned field)
{
	switch (field) {
	case 0: return __atomic_load_n(&zornPersonaWait, __ATOMIC_RELAXED);
	case 1: return __atomic_load_n(&zornPersonaTypes, __ATOMIC_RELAXED);
	case 2: return __atomic_load_n(&zornPersonaPathTypes, __ATOMIC_RELAXED);
	default: return 0;
	}
}
