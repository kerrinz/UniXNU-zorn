/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Aggregate original usermanagerd syscall outcomes without recording identities. */

static unsigned zornStockPersonaOutcomes;

unsigned
zorn26_stock_persona_outcomes(void)
{
	return __atomic_load_n(&zornStockPersonaOutcomes, __ATOMIC_RELAXED);
}

static void
zorn_stock_persona_outcome(uint32_t operation, int error)
{
	unsigned group;
	switch (operation) {
	case PERSONA_OP_ALLOC:
	case PERSONA_OP_PALLOC:
		group = 0;
		break;
	case PERSONA_OP_FIND:
	case PERSONA_OP_FIND_BY_TYPE:
		group = 1;
		break;
	case PERSONA_OP_GET:
	case PERSONA_OP_GETPATH:
	case PERSONA_OP_INFO:
	case PERSONA_OP_PIDINFO:
		group = 2;
		break;
	default:
		return;
	}
	char actor[33];
	proc_selfname(actor, sizeof(actor));
	if (strcmp(actor, "usermanagerd") != 0) {
		return;
	}
	unsigned outcome;
	switch (error) {
	case 0:
		outcome = 0;
		break;
	case EPERM:
		outcome = 1;
		break;
	case ESRCH:
		outcome = 2;
		break;
	default:
		outcome = 3;
		break;
	}
	__atomic_fetch_or(&zornStockPersonaOutcomes, 1u << (4 * group + outcome), __ATOMIC_RELAXED);
}
