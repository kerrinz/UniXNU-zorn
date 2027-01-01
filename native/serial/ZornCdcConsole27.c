// SPDX-License-Identifier: BSD-2-Clause-Patent
/* Unattended K80 (SM8650) DWC3 USB CDC ACM console and panic log streamer
 * for the official xnu-12377 (arm64e / 16 KiB page) bring-up path.
 * Derived from native/ios26/ZornUsbCdc26.c.
 */
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include <kern/processor.h>
#include <mach/thread_act.h>
#include <mach/mach_time.h>
#include <arm/caches_internal.h>
#include <machine/machine_routines.h>
#include <vm/pmap.h>
#include "../usb27/ZornUsbMode27.h"

#define HOUJI_HOST_TEST 1
#include "houji_usb_protocol.h"

extern vm_offset_t ml_io_map(vm_offset_t physical, vm_size_t size);
extern char *debug_buf_base;
extern char *debug_buf_ptr;
extern unsigned int debug_buf_size;
extern const char *debugger_message;
extern int disableConsoleOutput;
extern volatile uint32_t native_legacy_vsync_calls __attribute__((weak_import));
extern volatile uint32_t armcpu_smp_running __attribute__((weak_import));
extern volatile uint32_t armcpu_smp_step[16] __attribute__((weak_import));
extern volatile uint32_t armcpu_smp_fail[16] __attribute__((weak_import));
extern uint64_t cpu_ttep;
extern volatile uint64_t armcpu_ipi_interrupts __attribute__((weak_import));
extern volatile uint64_t armcpu_ipi_sent __attribute__((weak_import));
extern uint32_t cs_text_fixup_parsed __attribute__((weak_import));
extern uint32_t cs_text_fixup_applied __attribute__((weak_import));
extern void zorn_proc_probe27(void) __attribute__((weak_import));
extern uint32_t native_adreno_publish_stats(uint32_t *closed) __attribute__((weak_import));
extern bool native_adreno_fences(uint32_t *submitted, uint32_t *retired) __attribute__((weak_import));
extern volatile uint32_t native_legacy_direct[14] __attribute__((weak_import));
extern volatile uint32_t native_legacy_formats[10] __attribute__((weak_import));
extern volatile uint64_t native_legacy_e1_stats[16] __attribute__((weak_import));
extern volatile uint32_t native_vmm_hide_hits __attribute__((weak_import));
extern volatile uint32_t zorn_bl27_stats[4] __attribute__((weak_import));
extern volatile uint32_t native_data_persist_state __attribute__((weak_import));
extern volatile uint32_t native_data_persist_header __attribute__((weak_import));
extern volatile uint32_t native_data_write_back __attribute__((weak_import));
extern volatile uint64_t native_data_persist_present __attribute__((weak_import));
extern volatile uint64_t native_data_persist_writes __attribute__((weak_import));
extern volatile uint64_t native_data_persist_errors __attribute__((weak_import));
extern volatile int native_staged_apps_union_stage __attribute__((weak_import));
extern volatile int native_staged_apps_union_status __attribute__((weak_import));
extern volatile int native_ls_store_status __attribute__((weak_import));
extern volatile int native_gpu_addon3_stage __attribute__((weak_import));
extern volatile int native_gpu_addon3_status __attribute__((weak_import));
extern volatile int native_wifi_xpc_stage __attribute__((weak_import));
extern volatile int native_wifi_xpc_status __attribute__((weak_import));
extern volatile int native_wifi_bin_stage __attribute__((weak_import));
extern volatile int native_wifi_bin_status __attribute__((weak_import));
extern volatile int32_t zorn_bt_stats[8] __attribute__((weak_import));
extern volatile uint32_t zorn_wifi27_stats[8] __attribute__((weak_import));
extern volatile uint32_t zorn_touch27_perf[8] __attribute__((weak_import));
extern volatile uint32_t zorn_touch27_edge_install[3] __attribute__((weak_import));
extern volatile uint32_t zorn_touch27_edge_stats[4] __attribute__((weak_import));
extern volatile int32_t zorn_audio_stats[16] __attribute__((weak_import));
extern volatile int32_t zorn_sns_stats[9] __attribute__((weak_import));
extern volatile int32_t houji_battery_stats[16] __attribute__((weak_import));
extern volatile int32_t zorn_audio_svc_stats[8] __attribute__((weak_import));
extern volatile int32_t native_adsp_stats[16] __attribute__((weak_import));
extern void zorn_audio_pa_mute_for_reboot(void) __attribute__((weak_import));
extern volatile uint32_t native_usb_stats[54] __attribute__((weak_import));

static uint64_t
zorn_wdt_pet_smc(void)
{
	register uint64_t x0 __asm__("x0") = 0x86000007ull;
	register uint64_t x1 __asm__("x1") = 0;
	register uint64_t x2 __asm__("x2") = 0;
	register uint64_t x3 __asm__("x3") = 0;
	__asm__ volatile("smc #0"
	                 : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3)
	                 :: "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11",
	                    "x12", "x13", "x14", "x15", "x16", "x17", "cc", "memory");
	return x0;
}

static inline uint64_t
cnt_now(void)
{
	uint64_t v;
	__asm__ volatile("isb\n\tmrs %0, cntpct_el0" : "=r"(v) :: "memory");
	return v;
}

static inline uint64_t
cnt_freq(void)
{
	uint64_t f;
	__asm__ volatile("mrs %0, cntfrq_el0" : "=r"(f));
	return f ? f : 19200000ull;
}

static void
cnt_delay_us(uint32_t us)
{
	uint64_t ticks = (cnt_freq() * (uint64_t)us + 999999ull) / 1000000ull;
	if (!ticks) {
		ticks = 1ull;
	}
	uint64_t start = cnt_now();
	while ((cnt_now() - start) < ticks) {
		__asm__ volatile("yield" ::: "memory");
	}
}

static void __attribute__((noreturn))
zorn_psci_reset(void)
{
	__asm__ volatile("dsb sy" ::: "memory");
	register uint64_t x0 __asm__("x0") = 0x84000009ull;
	register uint64_t x1 __asm__("x1") = 0;
	register uint64_t x2 __asm__("x2") = 0;
	register uint64_t x3 __asm__("x3") = 0;
	__asm__ volatile("smc #0" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3)
	    :: "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12",
	       "x13", "x14", "x15", "x16", "x17", "cc", "memory");
	for (;;) {
		__asm__ volatile("yield" ::: "memory");
	}
}

#define GCTL         0xc110
#define USB2PHY      0xc200
#define USB3PIPE     0xc2c0
#define USB2_SUSPHY  (1u << 6)
#define USB3_SUSPHY  (1u << 17)
#define LINK_REQUEST (15u << 5)
#define GEVNTADRLO   0xc400
#define GEVNTADRHI   0xc404
#define GEVNTSIZ     0xc408
#define GEVNTCOUNT   0xc40c
#define DCFG         0xc700
#define DCTL         0xc704
#define DEVTEN       0xc708
#define DSTS         0xc70c
#define DALEPENA     0xc720
#define EPBASE(n)    (0xc800 + 16u * (n))

#define RUN          (1u << 31)
#define RESET        (1u << 30)
#define HALTED       (1u << 22)
#define ACTIVE       (1u << 10)
#define FORCE_REMOVE (1u << 11)

#define SET_CONFIG   1u
#define SET_RESOURCE 2u
#define STALL        4u
#define CLEAR_STALL  5u
#define START        6u
#define END          8u
#define START_CONFIG 9u

#define T_NORMAL     (1u << 4)
#define T_SETUP      (2u << 4)
#define T_STATUS2    (3u << 4)
#define T_STATUS3    (4u << 4)
#define T_DATA       (5u << 4)
#define HWO          1u
#define TRB_FLAGS    (HWO | 2u | (1u << 10) | (1u << 11))

#define EVENTS       0x0000u
#define EVENT_SIZE   4096u
#define SETUP        0x1200u
#define DATA         0x1300u
#define NOTIFY       0x1500u
#define TX           0x2000u
#define TX_SIZE      2048u
#define RX           0x3000u
#define RX_SIZE      2048u
#define DMA_SIZE     16384u

#define LOG_BUF_SIZE 65536u
#define LOG_BUF_MASK (LOG_BUF_SIZE - 1u)

_Static_assert(EVENTS + EVENT_SIZE <= 0x1000u, "EVENT ring overlaps TRB slots");
_Static_assert(TX + TX_SIZE <= RX, "TX overlaps RX");
_Static_assert(RX + RX_SIZE <= DMA_SIZE, "RX exceeds DMA buffer");

static const unsigned trb_off[6] = { 0x1000u, 0x1040u, 0x1080u, 0x10c0u, 0x1100u, 0x1140u };
static const char *const usb_strings[] = {
	NULL,
	"UniXNU",
	"Redmi K80 XNU27 CDC",
	"ZORN27CDC0001",
};
static const unsigned ref_offsets[2] = { 0x1118u, 0x1108u };

static uint8_t zorn_cdc_dma_raw[DMA_SIZE * 2u];
static char zorn_log_buf[LOG_BUF_SIZE];
static volatile uint32_t zorn_log_w = 0;
static uint32_t zorn_log_r = 0;

static volatile unsigned zorn_cdc_owner = 0;
static volatile unsigned zorn_in_panic = 0;
static volatile unsigned zorn_panic_draining = 0;
static volatile unsigned zorn_early_done = 0;
static volatile unsigned zorn_started = 0;

static struct {
	vm_offset_t regs;
	vm_offset_t qs;
	vm_offset_t tcsr;
	bool mapped;
} mmio;

static struct {
	int last_hw_rc;
	uint32_t width;
	uint32_t gctl;
	uint32_t dctl;
	uint32_t dsts;
} hw_diag;

static struct {
	vm_offset_t regs;
	vm_offset_t qs;
	vm_offset_t dma;
	uint64_t pa;
	uint32_t pos;
	uint32_t events;
	uint32_t setups;
	uint32_t mps;
	unsigned resource[6];
	unsigned requested[6];
	bool busy[6];
	bool failed;
	bool configured;
	bool dtr;
	bool notify;
	bool hw_ready;
	enum { SETUP_PHASE, DATA_PHASE, WAIT2, WAIT3, STATUS_PHASE } phase;
	bool data_in;
	bool set_line;
	uint8_t coding[7];
	int sleep_channel;
	uint32_t phy[5];
	uint32_t clocks[13];
	unsigned owned_refs;
} u;

static bool owner_enter(void);
static void owner_leave(void);
static void zorn_cdc_service_once(void);

void
zorn_cdc_log_putc(char c)
{
	uint32_t idx = __atomic_fetch_add(&zorn_log_w, 1u, __ATOMIC_RELAXED);
	zorn_log_buf[idx & LOG_BUF_MASK] = c;
	if (c == '\n' && u.hw_ready && u.configured && u.dtr && !u.failed &&
	    !__atomic_load_n(&zorn_in_panic, __ATOMIC_ACQUIRE) && owner_enter()) {
		if (u.hw_ready && u.configured && u.dtr && !u.failed &&
		    !__atomic_load_n(&zorn_in_panic, __ATOMIC_ACQUIRE)) {
			uint64_t deadline = cnt_now() + (cnt_freq() / 200ull);
			while (!u.failed) {
				zorn_cdc_service_once();
				if (!u.busy[3] &&
				    zorn_log_r == __atomic_load_n(&zorn_log_w, __ATOMIC_ACQUIRE)) {
					break;
				}
				if ((int64_t)(cnt_now() - deadline) >= 0) {
					break;
				}
				cnt_delay_us(50);
			}
		}
		owner_leave();
	}
}

static void
zorn_cdc_log_append(const char *s, size_t n)
{
	if (!s || !n) {
		return;
	}
	for (size_t i = 0; i < n; i++) {
		zorn_cdc_log_putc(s[i]);
	}
}

static void
log_str(const char *s)
{
	if (!s) {
		return;
	}
	while (*s) {
		zorn_cdc_log_putc(*s++);
	}
}

static void
log_hex(uint64_t v)
{
	static const char hex[] = "0123456789abcdef";
	char buf[16];
	int n = 0;
	if (!v) {
		zorn_cdc_log_putc('0');
		return;
	}
	while (v && n < 16) {
		buf[n++] = hex[v & 0xfu];
		v >>= 4;
	}
	while (n-- > 0) {
		zorn_cdc_log_putc(buf[n]);
	}
}

static void
log_dec(int64_t v)
{
	char buf[24];
	int n = 0;
	uint64_t uv;
	if (v < 0) {
		zorn_cdc_log_putc('-');
		uv = (uint64_t)(-(v + 1)) + 1ull;
	} else {
		uv = (uint64_t)v;
	}
	if (!uv) {
		zorn_cdc_log_putc('0');
		return;
	}
	while (uv && n < 24) {
		buf[n++] = (char)('0' + (uv % 10ull));
		uv /= 10ull;
	}
	while (n-- > 0) {
		zorn_cdc_log_putc(buf[n]);
	}
}

static bool
owner_enter(void)
{
	unsigned empty = 0;
	return __atomic_compare_exchange_n(&zorn_cdc_owner, &empty, 1u, false,
	    __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}

static void
owner_leave(void)
{
	__atomic_store_n(&zorn_cdc_owner, 0u, __ATOMIC_RELEASE);
}

static uint32_t
read_reg(vm_offset_t base, unsigned off)
{
	uint32_t v = *(volatile uint32_t *)(base + off);
	__asm__ volatile("dmb oshld" ::: "memory");
	return v;
}

static uint32_t
rd(unsigned off)
{
	return read_reg(u.regs, off);
}

static void
wr(unsigned off, uint32_t v)
{
	*(volatile uint32_t *)(u.regs + off) = v;
	__asm__ volatile("dsb sy" ::: "memory");
}

static void
sync_dma(unsigned off, unsigned size)
{
	if (!size) {
		return;
	}
	uint64_t ctr;
	__asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
	size_t line = (size_t)4u << ((ctr >> 16) & 0xfu);
	if (line < 16u) {
		line = 64u;
	}
	uintptr_t start = (uintptr_t)(u.dma + off) & ~(line - 1u);
	uintptr_t end = (uintptr_t)(u.dma + off + size);
	__asm__ volatile("dmb sy" ::: "memory");
	for (uintptr_t p = start; p < end; p += line) {
		__asm__ volatile("dc civac, %0" :: "r"(p) : "memory");
	}
	__asm__ volatile("dsb sy" ::: "memory");
}

static void
cdc_fail(void)
{
	u.failed = true;
}

static int
epcmd(unsigned ep, unsigned cmd, uint32_t p0, uint32_t p1, uint32_t p2)
{
	if (u.failed || ep >= 6u) {
		return -1;
	}
	wr(EPBASE(ep) + 8u, p0);
	wr(EPBASE(ep) + 4u, p1);
	wr(EPBASE(ep), p2);
	wr(EPBASE(ep) + 12u, cmd | ACTIVE);
	for (unsigned n = 0; n < 1000u; n++) {
		uint32_t v = rd(EPBASE(ep) + 12u);
		if (!(v & ACTIVE)) {
			if ((v >> 12) & 15u) {
				cdc_fail();
				return -1;
			}
			if ((cmd & 15u) == START) {
				u.resource[ep] = (v >> 16) & 0x7fu;
			}
			return 0;
		}
		cnt_delay_us(1);
	}
	cdc_fail();
	return -1;
}

static void
transfer(unsigned ep, unsigned buf, unsigned length, unsigned kind)
{
	if (u.failed) {
		return;
	}
	if (ep >= 6u || u.busy[ep] || buf > DMA_SIZE || length > DMA_SIZE - buf) {
		cdc_fail();
		return;
	}
	unsigned off = trb_off[ep];
	uint64_t p = u.pa + buf;
	uint64_t t = u.pa + off;
	volatile uint32_t *trb = (volatile uint32_t *)(u.dma + off);
	trb[0] = (uint32_t)p;
	trb[1] = (uint32_t)(p >> 32);
	trb[2] = length;
	trb[3] = kind | TRB_FLAGS;
	u.requested[ep] = length;
	if (length) {
		sync_dma(buf, length);
	}
	sync_dma(off, 16u);
	u.busy[ep] = true;
	(void)epcmd(ep, START, (uint32_t)(t >> 32), (uint32_t)t, 0);
}

static int
complete(unsigned ep)
{
	if (ep >= 6u || !u.busy[ep]) {
		cdc_fail();
		return -1;
	}
	sync_dma(trb_off[ep], 16u);
	volatile uint32_t *t = (volatile uint32_t *)(u.dma + trb_off[ep]);
	unsigned left = t[2] & 0xffffffu;
	if ((t[3] & HWO) || (t[2] >> 28) || left > u.requested[ep]) {
		cdc_fail();
		return -1;
	}
	u.busy[ep] = false;
	return (int)(u.requested[ep] - left);
}

static void
setup_arm(void)
{
	u.phase = SETUP_PHASE;
	transfer(0, SETUP, 8u, T_SETUP);
}

static void
stall(void)
{
	(void)epcmd(0, STALL, 0, 0, 0);
	setup_arm();
}

static void
stop_data(void)
{
	for (unsigned ep = 2u; ep < 6u; ep++) {
		if (u.busy[ep]) {
			if (!u.resource[ep] || epcmd(ep, END | FORCE_REMOVE | (u.resource[ep] << 16), 0, 0, 0)) {
				return;
			}
			u.busy[ep] = false;
		}
	}
	wr(DALEPENA, 3u);
	u.configured = false;
	u.dtr = false;
	u.notify = false;
}

static void
configure(void)
{
	if (u.configured || u.failed) {
		return;
	}
	if (epcmd(0, START_CONFIG | (2u << 16), 0, 0, 0) ||
	    epcmd(2, SET_CONFIG, (2u << 1) | (u.mps << 3), (1u << 8) | (2u << 25), 0) ||
	    epcmd(2, SET_RESOURCE, 1u, 0, 0) ||
	    epcmd(3, SET_CONFIG, (2u << 1) | (u.mps << 3) | (1u << 17), (1u << 8) | (3u << 25), 0) ||
	    epcmd(3, SET_RESOURCE, 1u, 0, 0) ||
	    epcmd(5, SET_CONFIG, (3u << 1) | (16u << 3) | (2u << 17), (1u << 8) | (8u << 16) | (5u << 25), 0) ||
	    epcmd(5, SET_RESOURCE, 1u, 0, 0)) {
		return;
	}
	wr(DALEPENA, 3u | (1u << 2) | (1u << 3) | (1u << 5));
	u.configured = true;
}

static unsigned
string_desc(unsigned index, uint8_t *data)
{
	if (!index) {
		data[0] = 4u;
		data[1] = 3u;
		data[2] = 9u;
		data[3] = 4u;
		return 4u;
	}
	if (index >= sizeof(usb_strings) / sizeof(usb_strings[0])) {
		return 0;
	}
	unsigned n = 2u;
	for (const char *s = usb_strings[index]; *s && n < 126u; s++) {
		data[n++] = (uint8_t)*s;
		data[n++] = 0u;
	}
	data[0] = (uint8_t)n;
	data[1] = 3u;
	return n;
}

static void
handle_setup(void)
{
	sync_dma(SETUP, 8u);
	const uint8_t *s = (const uint8_t *)(u.dma + SETUP);
	uint8_t *data = (uint8_t *)(u.dma + DATA);
	uint16_t value = (uint16_t)(s[2] | ((uint16_t)s[3] << 8));
	uint16_t index = (uint16_t)(s[4] | ((uint16_t)s[5] << 8));
	uint16_t length = (uint16_t)(s[6] | ((uint16_t)s[7] << 8));
	unsigned n = 0;
	int kind = vusb_request(s[0], s[1], value, index, length);
	u.data_in = (s[0] & 0x80u) != 0;
	u.set_line = false;
	u.setups++;
	switch (kind) {
	case VUSB_DESC:
		switch (value >> 8) {
		case 1:
			if (value & 255u) {
				break;
			}
			memcpy(data, vusb_device, sizeof(vusb_device));
			n = sizeof(vusb_device);
			break;
		case 2:
		case 7:
			if (value & 255u) {
				break;
			}
			memcpy(data, vusb_config, sizeof(vusb_config));
			n = sizeof(vusb_config);
			data[1] = (uint8_t)(value >> 8);
			for (unsigned i = 0; i < n; i += data[i]) {
				if (data[i + 1] == 5u && (data[i + 3] & 3u) == 2u) {
					unsigned m = (value >> 8) == 7u ? (u.mps == 512u ? 64u : 512u) : u.mps;
					data[i + 4] = (uint8_t)m;
					data[i + 5] = (uint8_t)(m >> 8);
				}
			}
			break;
		case 3:
			n = string_desc(value & 255u, data);
			break;
		case 6:
			if (!(value & 255u)) {
				memcpy(data, vusb_qualifier, sizeof(vusb_qualifier));
				n = sizeof(vusb_qualifier);
			}
			break;
		default:
			break;
		}
		if (!n) {
			stall();
			return;
		}
		break;
	case VUSB_ADDRESS:
		wr(DCFG, (rd(DCFG) & ~(127u << 3)) | ((uint32_t)value << 3));
		break;
	case VUSB_CONFIG:
		if (!value && u.configured) {
			cdc_fail();
			return;
		}
		if (value) {
			configure();
		}
		break;
	case VUSB_GET_CONFIG:
		data[0] = u.configured ? 1u : 0u;
		n = 1u;
		break;
	case VUSB_STATUS:
		data[0] = 0u;
		data[1] = 0u;
		n = 2u;
		break;
	case VUSB_INTERFACE:
		break;
	case VUSB_GET_INTERFACE:
		data[0] = 0u;
		n = 1u;
		break;
	case VUSB_SET_LINE:
		u.set_line = true;
		break;
	case VUSB_GET_LINE:
		memcpy(data, u.coding, 7u);
		n = 7u;
		break;
	case VUSB_CONTROL:
		if (u.configured) {
			u.dtr = (value & 1u) != 0;
			u.notify = true;
		}
		break;
	case VUSB_BREAK:
		break;
	case VUSB_CLEAR_HALT: {
		unsigned ep = (unsigned)(index & 15u) * 2u + (unsigned)((index >> 7) & 1u);
		if (u.busy[ep]) {
			cdc_fail();
			return;
		}
		(void)epcmd(ep, CLEAR_STALL, 0, 0, 0);
		break;
	}
	default:
		stall();
		return;
	}
	if (u.failed) {
		return;
	}
	if (!length) {
		u.phase = WAIT2;
		return;
	}
	u.phase = DATA_PHASE;
	if (u.data_in) {
		transfer(1, DATA, n < length ? n : length, T_DATA);
	} else if (u.set_line) {
		transfer(0, DATA, 64u, T_DATA);
	} else {
		stall();
	}
}

static void
event(uint32_t e)
{
	if (e & 1u) {
		if ((e & 0xfeu) != 0) {
			cdc_fail();
			return;
		}
		unsigned type = (e >> 8) & 15u;
		if (type == 1u) {
			if (u.configured) {
				stop_data();
				cdc_fail();
				return;
			}
			wr(DCFG, rd(DCFG) & ~(127u << 3));
		} else if (type == 2u) {
			unsigned speed = rd(DSTS) & 7u;
			if (speed != 0u && speed != 1u && speed != 3u) {
				cdc_fail();
				return;
			}
			u.mps = (speed == 0u) ? 512u : 64u;
			(void)epcmd(0, SET_CONFIG, (64u << 3) | (2u << 30), (1u << 8) | (1u << 10), 0);
			(void)epcmd(1, SET_CONFIG, (64u << 3) | (2u << 30), (1u << 8) | (1u << 10) | (1u << 25), 0);
		} else if (!type && u.configured) {
			cdc_fail();
		} else if (type == 9u || type == 11u) {
			cdc_fail();
		}
		return;
	}
	unsigned ep = (e >> 1) & 31u;
	unsigned type = (e >> 6) & 15u;
	unsigned status = (e >> 12) & 15u;
	if (type == 1u) {
		int n = complete(ep);
		if (n < 0) {
			return;
		}
		if (status & 1u) {
			cdc_fail();
			return;
		}
		if (ep > 1u) {
			return;
		}
		switch (u.phase) {
		case SETUP_PHASE:
			if (ep != 0u || n != 8) {
				cdc_fail();
			} else {
				handle_setup();
			}
			break;
		case DATA_PHASE:
			if (u.set_line) {
				if (ep != 0u || n != 7) {
					cdc_fail();
					break;
				}
				sync_dma(DATA, 64u);
				memcpy(u.coding, (void *)(u.dma + DATA), 7u);
			}
			u.phase = WAIT3;
			break;
		case STATUS_PHASE:
			setup_arm();
			break;
		default:
			cdc_fail();
			break;
		}
	} else if (ep <= 1u && type == 3u && status == 2u && (u.phase == WAIT2 || u.phase == WAIT3)) {
		unsigned direction = (u.phase == WAIT2) ? 1u : (u.data_in ? 0u : 1u);
		if (ep != direction) {
			cdc_fail();
			return;
		}
		unsigned kind = (u.phase == WAIT3) ? T_STATUS3 : T_STATUS2;
		u.phase = STATUS_PHASE;
		transfer(ep, DATA, 0u, kind);
	}
}

static void
poll_events(void)
{
	unsigned count = rd(GEVNTCOUNT) & 0xffffu;
	if (count > EVENT_SIZE || (count & 3u)) {
		cdc_fail();
		return;
	}
	if (!count) {
		return;
	}
	sync_dma(EVENTS, EVENT_SIZE);
	for (unsigned i = 0; i < count && !u.failed; i += 4u) {
		uint32_t e = *(volatile uint32_t *)(u.dma + u.pos);
		u.pos = (u.pos + 4u) % EVENT_SIZE;
		u.events++;
		event(e);
	}
	wr(GEVNTCOUNT, count);
}

static void
transmit(void)
{
	if (!u.configured || !u.dtr || u.failed || u.phase != SETUP_PHASE) {
		return;
	}
	if (u.notify && !u.busy[5]) {
		const uint8_t msg[10] = { 0xa1, 0x20, 0, 0, 0, 0, 2, 0, 3, 0 };
		memcpy((void *)(u.dma + NOTIFY), msg, sizeof(msg));
		u.notify = false;
		transfer(5, NOTIFY, sizeof(msg), T_NORMAL);
	}
	if (u.busy[3]) {
		return;
	}
	uint32_t w = __atomic_load_n(&zorn_log_w, __ATOMIC_ACQUIRE);
	if (w - zorn_log_r > LOG_BUF_SIZE) {
		zorn_log_r = w - LOG_BUF_SIZE;
	}
	uint32_t avail = w - zorn_log_r;
	if (!avail) {
		return;
	}
	unsigned max_chunk = (u.mps > 1u) ? (u.mps - 1u) : 63u;
	if (max_chunk > TX_SIZE) {
		max_chunk = TX_SIZE;
	}
	unsigned n = avail < max_chunk ? avail : max_chunk;
	uint8_t *dst = (uint8_t *)(u.dma + TX);
	for (unsigned i = 0; i < n; i++) {
		dst[i] = (uint8_t)zorn_log_buf[(zorn_log_r + i) & LOG_BUF_MASK];
	}
	zorn_log_r += n;
	transfer(3, TX, n, T_NORMAL);
}

static void
zorn_cdc_service_once(void)
{
	if (zorn_usb_native()) return;
	if (!u.hw_ready || u.failed) {
		return;
	}
	poll_events();
	transmit();
}

static void
ref_vote(vm_offset_t tcsr, unsigned index, bool enable)
{
	const unsigned offset = ref_offsets[index];
	const uint32_t value = read_reg(tcsr, offset);
	*(volatile uint32_t *)(tcsr + offset) = (value & ~1u) | (enable ? 1u : 0u);
	__asm__ volatile("dsb sy" ::: "memory");
	cnt_delay_us(10);
}

static void
restore_refs(vm_offset_t tcsr)
{
	for (unsigned i = 2u; i-- > 0;) {
		if (u.owned_refs & (1u << i)) {
			ref_vote(tcsr, i, false);
		}
	}
}

static bool
prepare_refs(vm_offset_t tcsr)
{
	for (unsigned i = 0; i < 2u; i++) {
		if (!(u.clocks[4u + i] & 1u)) {
			u.owned_refs |= (1u << i);
			ref_vote(tcsr, i, true);
		}
		u.clocks[8u + i] = read_reg(tcsr, ref_offsets[i]);
		if ((u.clocks[8u + i] & 0x80000001u) != 1u) {
			restore_refs(tcsr);
			return false;
		}
	}
	return true;
}

void
zorn_cdc_early_init(void)
{
	if (__atomic_exchange_n(&zorn_early_done, 1u, __ATOMIC_ACQ_REL)) {
		return;
	}
	/* Publish cpu_ttep to PoC so PSCI secondary CPUs (MMU off) never read 0. */
	__asm__ volatile("dc civac, %0\n\tdsb sy\n\tisb" :: "r"(&cpu_ttep) : "memory");
	if (zorn_usb_native()) return;
	mmio.regs = ml_io_map(0x0a600000ul, 0x10000ul);
	vm_offset_t qs_base = ml_io_map(0x0a6f8000ul, 0x4000ul);
	mmio.qs = qs_base ? (qs_base + 0x800u) : 0;
	mmio.tcsr = ml_io_map(0x01ff0000ul, 0x4000ul);
	mmio.mapped = (mmio.regs && mmio.qs && mmio.tcsr);

	log_str("[ZORN27] early_init mmio=");
	log_dec(mmio.mapped ? 1 : 0);
	zorn_cdc_log_putc('\n');
}

static int
zorn_cdc_hw_init(void)
{
	if (zorn_usb_native()) return -18;
	if (u.hw_ready) {
		return 0;
	}
	memset(&u, 0, sizeof(u));
	hw_diag.last_hw_rc = 0;
	hw_diag.width = 0;
	hw_diag.gctl = 0;
	hw_diag.dctl = 0;
	hw_diag.dsts = 0;
	u.mps = 512u;
	u.coding[1] = 0xc2u;
	u.coding[2] = 1u;
	u.coding[6] = 8u;

	if (!mmio.mapped) {
		hw_diag.last_hw_rc = -2;
		return -2;
	}

	vm_offset_t aligned = ((vm_offset_t)zorn_cdc_dma_raw + 0x3fffu) & ~(vm_offset_t)0x3fffu;
	uint64_t pa0 = (uint64_t)kvtophys(aligned);
	if (!pa0 || (pa0 & 0x3fffu)) {
		hw_diag.last_hw_rc = -1;
		return -1;
	}
	u.dma = aligned;
	u.pa = pa0;
	u.regs = mmio.regs;
	u.qs = mmio.qs;
	vm_offset_t tcsr = mmio.tcsr;

	hw_diag.gctl = rd(GCTL);
	hw_diag.dctl = rd(DCTL);
	hw_diag.dsts = rd(DSTS);
	unsigned width = rd(0xc140u) >> 24;
	hw_diag.width = width;
	if (width < 36u || width > 64u ||
	    (width < 64u && (u.pa + DMA_SIZE - 1u) >= (1ull << width))) {
		hw_diag.last_hw_rc = -3;
		return -3;
	}

	wr(DEVTEN, 0u);
	wr(DCTL, rd(DCTL) & ~(RUN | LINK_REQUEST));
	unsigned i;
	for (i = 0; i < 500u && !(rd(DSTS) & HALTED); i++) {
		cnt_delay_us(1000);
	}
	if (!(rd(DSTS) & HALTED)) {
		hw_diag.last_hw_rc = -8;
		return -8;
	}
	/* 50 ms SE0 settle so host sees a clean bus detach before reset/re-attach. */
	cnt_delay_us(50000);

	u.clocks[4] = read_reg(tcsr, 0x1118u);
	u.clocks[5] = read_reg(tcsr, 0x1108u);
	if (!prepare_refs(tcsr)) {
		hw_diag.last_hw_rc = -13;
		return -13;
	}

	u.phy[0] = rd(USB2PHY);
	u.phy[1] = rd(USB3PIPE);
	wr(USB2PHY, u.phy[0] & ~USB2_SUSPHY);
	wr(USB3PIPE, u.phy[1] & ~USB3_SUSPHY);
	u.phy[2] = rd(USB2PHY);
	u.phy[3] = rd(USB3PIPE);
	if ((u.phy[2] & USB2_SUSPHY) || (u.phy[3] & USB3_SUSPHY)) {
		restore_refs(tcsr);
		hw_diag.last_hw_rc = -11;
		return -11;
	}

	wr(DCTL, (rd(DCTL) & ~(RUN | LINK_REQUEST)) | RESET);
	for (i = 0; i < 200u && (rd(DCTL) & RESET); i++) {
		cnt_delay_us(1000);
	}
	u.phy[4] = rd(DCTL);
	if (u.phy[4] & RESET) {
		restore_refs(tcsr);
		hw_diag.last_hw_rc = -9;
		return -9;
	}

	memset((void *)u.dma, 0, DMA_SIZE);
	sync_dma(0u, DMA_SIZE);

	wr(GEVNTADRLO, (uint32_t)u.pa);
	wr(GEVNTADRHI, (uint32_t)(u.pa >> 32));
	if (rd(GEVNTADRHI) != (uint32_t)(u.pa >> 32)) {
		restore_refs(tcsr);
		hw_diag.last_hw_rc = -10;
		return -10;
	}
	wr(GEVNTSIZ, (1u << 31) | EVENT_SIZE);
	wr(GEVNTCOUNT, rd(GEVNTCOUNT) & 0xffffu);
	wr(DCFG, rd(DCFG) & ~(7u | (127u << 3)));
	if (epcmd(0, START_CONFIG, 0, 0, 0) ||
	    epcmd(0, SET_CONFIG, 64u << 3, (1u << 8) | (1u << 10), 0) ||
	    epcmd(0, SET_RESOURCE, 1u, 0, 0) ||
	    epcmd(1, SET_CONFIG, 64u << 3, (1u << 8) | (1u << 10) | (1u << 25), 0) ||
	    epcmd(1, SET_RESOURCE, 1u, 0, 0)) {
		restore_refs(tcsr);
		hw_diag.last_hw_rc = -15;
		return -15;
	}
	wr(DALEPENA, 3u);
	setup_arm();
	if (u.failed) {
		restore_refs(tcsr);
		hw_diag.last_hw_rc = -16;
		return -16;
	}

	uint32_t hs = read_reg(u.qs, 0x10u);
	*(volatile uint32_t *)(u.qs + 0x10u) = hs | (1u << 20) | (1u << 28);
	__asm__ volatile("dsb sy" ::: "memory");
	wr(DEVTEN, 7u | (1u << 9) | (1u << 11));
	wr(DCTL, (rd(DCTL) & ~LINK_REQUEST) | RUN);
	for (i = 0; i < 500u && (rd(DSTS) & HALTED); i++) {
		cnt_delay_us(1000);
	}
	if (rd(DSTS) & HALTED) {
		restore_refs(tcsr);
		hw_diag.last_hw_rc = -17;
		return -17;
	}
	u.hw_ready = true;
	hw_diag.last_hw_rc = 0;
	return 0;
}

static void
zorn_cdc_thread(void *arg, wait_result_t res)
{
	(void)arg;
	(void)res;
	thread_bind(master_processor);
	unsigned wdt_hold_sec = 0;
	PE_parse_boot_argn("zorn_wdt_hold", &wdt_hold_sec, sizeof(wdt_hold_sec));
	if (wdt_hold_sec > 3600u) {
		wdt_hold_sec = 3600u;
	}
	if (wdt_hold_sec > 0u && !__atomic_load_n(&zorn_in_panic, __ATOMIC_ACQUIRE)) {
		(void)zorn_wdt_pet_smc();
	}
	uint64_t hb_interval = cnt_freq() * 5ull;
	uint64_t next_hb = cnt_now() + hb_interval;
	uint32_t hb_count = 0;
	while (!__atomic_load_n(&zorn_in_panic, __ATOMIC_ACQUIRE)) {
		bool do_proc_probe = false;
		if (disableConsoleOutput) {
			disableConsoleOutput = 0;
		}
		if (owner_enter()) {
			if (!__atomic_load_n(&zorn_in_panic, __ATOMIC_ACQUIRE)) {
				uint64_t now = cnt_now();
				if ((int64_t)(now - next_hb) >= 0) {
					hb_count++;
					if ((hb_count % 4u) == 0u) do_proc_probe = true;
					next_hb = now + hb_interval;
					log_str("[ZORN27] hb=");
					log_dec((int64_t)hb_count);
					log_str(" ev=");
					log_dec((int64_t)u.events);
					if (&native_legacy_vsync_calls) {
						log_str(" vs=");
						log_dec((int64_t)native_legacy_vsync_calls);
					}
					if (&cs_text_fixup_parsed && &cs_text_fixup_applied) {
						log_str(" fx=");
						log_dec((int64_t)cs_text_fixup_parsed);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)cs_text_fixup_applied);
					}
					if (&armcpu_smp_running) {
						log_str(" smp=");
						log_dec((int64_t)armcpu_smp_running);
					}
					if (hb_count == 1u && &armcpu_smp_step && &armcpu_smp_fail) {
						log_str(" st=");
						for (unsigned ci = 1; ci < 8; ++ci) {
							if (ci > 1) zorn_cdc_log_putc(',');
							log_dec((int64_t)armcpu_smp_step[ci]);
							if (armcpu_smp_fail[ci]) {
								zorn_cdc_log_putc('f');
								log_dec((int64_t)armcpu_smp_fail[ci]);
							}
						}
					}
					if (&armcpu_ipi_interrupts && &armcpu_ipi_sent) {
						log_str(" ipi=");
						log_dec((int64_t)armcpu_ipi_interrupts);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)armcpu_ipi_sent);
					}
					if (&native_adreno_publish_stats) {
						uint32_t gpu_closed = 0;
						uint32_t gpu_opened = native_adreno_publish_stats(&gpu_closed);
						log_str(" gpu=");
						log_dec((int64_t)gpu_opened);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)gpu_closed);
					}
					if (&native_adreno_fences) {
						uint32_t f_sub = 0, f_ret = 0;
						if (native_adreno_fences(&f_sub, &f_ret)) {
							log_str(" f=");
							log_dec((int64_t)f_sub);
							zorn_cdc_log_putc('/');
							log_dec((int64_t)f_ret);
						}
					}
					if (&native_legacy_direct) {
						log_str(" dpu=");
						log_dec((int64_t)native_legacy_direct[0]);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)native_legacy_direct[1]);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)native_legacy_direct[2]);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)native_legacy_direct[3]);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)native_legacy_direct[7]);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)native_legacy_direct[4]);
					}
					if (&native_legacy_formats) {
						log_str(" fmt=");
						log_dec((int64_t)native_legacy_formats[0]);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)native_legacy_formats[1]);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)native_legacy_formats[2]);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)native_legacy_formats[3]);
						zorn_cdc_log_putc(':');
						log_dec((int64_t)native_legacy_formats[5]);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)native_legacy_formats[8]);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)native_legacy_formats[9]);
					}
					if (&native_legacy_e1_stats) {
						log_str(" e1=");
						log_dec((int64_t)native_legacy_e1_stats[0]);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)native_legacy_e1_stats[1]);
					}
					if (&native_vmm_hide_hits) {
						log_str(" vh=");
						log_dec((int64_t)native_vmm_hide_hits);
					}
					if (&zorn_bl27_stats && zorn_bl27_stats[0]) {
						log_str(" bl=");
						log_dec((int64_t)zorn_bl27_stats[1]);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)zorn_bl27_stats[2]);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)zorn_bl27_stats[3]);
					}
					if (&native_data_persist_state && &native_data_persist_header &&
					    &native_data_write_back && &native_data_persist_present &&
					    &native_data_persist_writes && &native_data_persist_errors) {
						log_str(" dp=");
						log_dec((int64_t)native_data_persist_state);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)native_data_persist_header);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)native_data_write_back);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)native_data_persist_present);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)native_data_persist_writes);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)native_data_persist_errors);
					}
					if (&native_staged_apps_union_stage && &native_staged_apps_union_status) {
						log_str(" sa=");
						log_dec((int64_t)native_staged_apps_union_stage);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)native_staged_apps_union_status);
					}
					if (&native_ls_store_status) {
						log_str(" ls=");
						log_dec((int64_t)native_ls_store_status);
					}
					if (&native_gpu_addon3_stage && &native_gpu_addon3_status) {
						log_str(" wp=");
						log_dec((int64_t)native_gpu_addon3_stage);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)native_gpu_addon3_status);
					}
					if (&zorn_bt_stats && zorn_bt_stats[0]) {
						log_str(" bt=");
						for (unsigned i = 0; i < 8; ++i) {
							if (i) zorn_cdc_log_putc('/');
							log_dec(zorn_bt_stats[i]);
						}
					}
					if (&zorn_wifi27_stats && zorn_wifi27_stats[0]) {
						log_str(" wf=");
						log_dec((int64_t)(int32_t)zorn_wifi27_stats[0]);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)zorn_wifi27_stats[2]);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)zorn_wifi27_stats[3]);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)zorn_wifi27_stats[4]);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)zorn_wifi27_stats[5]);
					}
					if (&native_wifi_xpc_stage && &native_wifi_xpc_status &&
					    &native_wifi_bin_stage && &native_wifi_bin_status) {
						log_str(" wx=");
						log_dec((int64_t)native_wifi_xpc_stage);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)native_wifi_xpc_status);
						zorn_cdc_log_putc(':');
						log_dec((int64_t)native_wifi_bin_stage);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)native_wifi_bin_status);
					}
					if (&zorn_touch27_perf && zorn_touch27_perf[0]) {
						uint32_t t_frames = zorn_touch27_perf[0];
						uint32_t t_avg_us = t_frames ? (zorn_touch27_perf[1] / t_frames) : 0u;
						uint32_t t_edge_inst = &zorn_touch27_edge_install ? zorn_touch27_edge_install[0] : 0u;
						uint32_t t_edge_hits = &zorn_touch27_edge_stats ? zorn_touch27_edge_stats[2] : 0u;
						log_str(" tp=");
						log_dec((int64_t)zorn_touch27_perf[3]);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)zorn_touch27_perf[4]);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)t_avg_us);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)zorn_touch27_perf[6]);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)zorn_touch27_perf[7]);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)t_edge_inst);
						zorn_cdc_log_putc(':');
						log_dec((int64_t)t_edge_hits);
					}
					if (&zorn_audio_stats && zorn_audio_stats[0] != 0) {
						log_str(" au=");
						log_dec((int64_t)zorn_audio_stats[0]);
						zorn_cdc_log_putc('/');
						log_dec((int64_t)zorn_audio_stats[1]);
						zorn_cdc_log_putc(':');
						log_dec((int64_t)(&native_adsp_stats ? native_adsp_stats[0] : 0));
						zorn_cdc_log_putc(':');
						log_dec((int64_t)zorn_audio_stats[3]);
						zorn_cdc_log_putc(':');
						log_dec((int64_t)(&zorn_audio_svc_stats ? zorn_audio_svc_stats[1] : 0));
						zorn_cdc_log_putc('/');
						log_dec((int64_t)(&zorn_audio_svc_stats ? zorn_audio_svc_stats[3] : 0));
						zorn_cdc_log_putc('/');
						log_dec((int64_t)(&zorn_audio_svc_stats ? zorn_audio_svc_stats[5] : 0));
						zorn_cdc_log_putc(':');
						log_dec((int64_t)(&zorn_audio_svc_stats ? zorn_audio_svc_stats[7] : 0));
					}
					if (&zorn_sns_stats && zorn_sns_stats[0]) {
						log_str(" sns=");
						for (unsigned i = 0; i < 9; ++i) {
							if (i) zorn_cdc_log_putc('/');
							log_dec(zorn_sns_stats[i]);
						}
					}
					if (&houji_battery_stats && houji_battery_stats[0] != 0) {
						log_str(" bat=");
						log_dec((int64_t)houji_battery_stats[0]); zorn_cdc_log_putc('/');
						log_dec((int64_t)(houji_battery_stats[1] / 100)); zorn_cdc_log_putc('/');
						log_dec((int64_t)houji_battery_stats[2]); zorn_cdc_log_putc('/');
						log_dec((int64_t)houji_battery_stats[3]); zorn_cdc_log_putc('/');
						log_dec((int64_t)houji_battery_stats[4]); zorn_cdc_log_putc('/');
						log_dec((int64_t)houji_battery_stats[5]); zorn_cdc_log_putc('/');
						log_dec((int64_t)houji_battery_stats[8]);
					}
					if (zorn_usb_native() && &native_usb_stats) {
						/* Stage, core ID, bank/slot, IRQs, start, power and VBUS. */
						log_str(" usb=");
						log_dec((int32_t)native_usb_stats[0]);
						static const unsigned fields[] = {1, 7, 11, 19, 20, 35};
						for (unsigned i = 0; i < sizeof(fields)/sizeof(fields[0]); ++i) {
							zorn_cdc_log_putc('/');
							log_hex(native_usb_stats[fields[i]]);
						}
					}
					if (wdt_hold_sec > 0u) {
						if (hb_count * 5u <= wdt_hold_sec) {
							uint64_t wrc = zorn_wdt_pet_smc();
							log_str(" wdt=");
							log_dec((int64_t)wrc);
						} else if (hb_count * 5u == wdt_hold_sec + 5u) {
							if (&zorn_audio_pa_mute_for_reboot) {
								zorn_audio_pa_mute_for_reboot();
							}
							log_str(" wdt=stop");
						}
					}
					zorn_cdc_log_putc('\n');
				}
				zorn_cdc_service_once();
			}
			owner_leave();
		}
		if (do_proc_probe && &zorn_proc_probe27 && !__atomic_load_n(&zorn_in_panic, __ATOMIC_ACQUIRE)) {
			zorn_proc_probe27();
		}
		uint64_t tick;
		clock_interval_to_deadline(1u, NSEC_PER_MSEC, &tick);
		(void)assert_wait_deadline(&u.sleep_channel, THREAD_UNINT, tick);
		thread_block(THREAD_CONTINUE_NULL);
	}
	thread_terminate(current_thread());
}

void
zorn_cdc_start(void)
{
	if (__atomic_exchange_n(&zorn_started, 1u, __ATOMIC_ACQ_REL)) {
		return;
	}
	static const char banner[] = "\n=== ZORN27 CDC CONSOLE START ===\n";
	zorn_cdc_log_append(banner, sizeof(banner) - 1u);
	int rc = -99;
	if (owner_enter()) {
		rc = zorn_cdc_hw_init();
		owner_leave();
	}
	int prev_dco = disableConsoleOutput;
	disableConsoleOutput = 0;
	log_str("[ZORN27] cdc_start hw_rc=");
	log_dec(rc);
	log_str(" dco=");
	log_dec(prev_dco);
	log_str(" pa=");
	log_hex(u.pa);
	log_str(" w=");
	log_dec((int64_t)hw_diag.width);
	log_str(" gctl=");
	log_hex(hw_diag.gctl);
	log_str(" dctl=");
	log_hex(hw_diag.dctl);
	log_str(" dsts=");
	log_hex(hw_diag.dsts);
	log_str(" clk=");
	for (unsigned i = 0; i < 13u; i++) {
		if (i) {
			zorn_cdc_log_putc('/');
		}
		log_hex(u.clocks[i]);
	}
	log_str(" phy=");
	for (unsigned i = 0; i < 5u; i++) {
		if (i) {
			zorn_cdc_log_putc('/');
		}
		log_hex(u.phy[i]);
	}
	zorn_cdc_log_putc('\n');

	if (rc == 0 && owner_enter()) {
		uint64_t freq = cnt_freq();
		uint64_t deadline = cnt_now() + freq * 8ull;
		uint64_t drained_since = 0;
		while (!u.failed) {
			zorn_cdc_service_once();
			uint64_t now = cnt_now();
			if ((int64_t)(now - deadline) >= 0) {
				break;
			}
			if (u.configured && u.dtr && !u.busy[3] &&
			    zorn_log_r == __atomic_load_n(&zorn_log_w, __ATOMIC_ACQUIRE)) {
				if (!drained_since) {
					drained_since = now;
				} else if ((now - drained_since) >= (freq * 3ull) / 10ull) {
					break;
				}
			} else {
				drained_since = 0;
			}
			cnt_delay_us(200);
		}
		owner_leave();
	}
	log_str("[ZORN27] cdc_start handshake ev=");
	log_dec((int64_t)u.events);
	log_str(" set=");
	log_dec((int64_t)u.setups);
	log_str(" cfg=");
	log_dec(u.configured ? 1 : 0);
	log_str(" dtr=");
	log_dec(u.dtr ? 1 : 0);
	log_str(" fail=");
	log_dec(u.failed ? 1 : 0);
	zorn_cdc_log_putc('\n');

	if (rc == 0 || zorn_usb_native()) {
		thread_t th = THREAD_NULL;
		if (kernel_thread_start(zorn_cdc_thread, NULL, &th) == KERN_SUCCESS && th != THREAD_NULL) {
			thread_deallocate(th);
		}
	}
}

void
zorn_cdc_stage(const char *tag)
{
	disableConsoleOutput = 0;
	log_str("[ZORN27] stage: ");
	log_str(tag ? tag : "(null)");
	zorn_cdc_log_putc('\n');

	if (zorn_usb_native() || !u.hw_ready || !u.configured || !u.dtr || u.failed) {
		return;
	}
	if (!owner_enter()) {
		return;
	}
	uint64_t freq = cnt_freq();
	uint64_t deadline = cnt_now() + (freq * 3ull) / 10ull;
	while (!u.failed) {
		zorn_cdc_service_once();
		if (!u.busy[3] && zorn_log_r == __atomic_load_n(&zorn_log_w, __ATOMIC_ACQUIRE)) {
			break;
		}
		if ((int64_t)(cnt_now() - deadline) >= 0) {
			break;
		}
		cnt_delay_us(200);
	}
	owner_leave();
}

void
zorn_cdc_panic_drain(void)
{
	disableConsoleOutput = 0;
	__atomic_store_n(&zorn_in_panic, 1u, __ATOMIC_RELEASE);
	if (&zorn_audio_pa_mute_for_reboot) {
		zorn_audio_pa_mute_for_reboot();
	}
	if (__atomic_exchange_n(&zorn_panic_draining, 1u, __ATOMIC_ACQ_REL)) {
		return;
	}
	if (zorn_usb_native()) {
		zorn_psci_reset();
		return;
	}
	static const char hdr[] = "\n=== ZORN27 PANIC DRAIN ===\n";
	static const char ftr[] = "\n=== END PANIC DRAIN ===\n";
	zorn_cdc_log_append(hdr, sizeof(hdr) - 1u);
	if (debugger_message) {
		size_t n = 0;
		while (n < 4096u && debugger_message[n]) {
			n++;
		}
		zorn_cdc_log_append(debugger_message, n);
		zorn_cdc_log_putc('\n');
	}
	if (debug_buf_base && debug_buf_ptr > debug_buf_base) {
		size_t avail = (size_t)(debug_buf_ptr - debug_buf_base);
		if (debug_buf_size && avail > (size_t)debug_buf_size) {
			avail = (size_t)debug_buf_size;
		}
		if (avail > 32768u) {
			avail = 32768u;
		}
		zorn_cdc_log_append(debug_buf_base, avail);
	}
	zorn_cdc_log_append(ftr, sizeof(ftr) - 1u);

	uint64_t freq = cnt_freq();
	if (!u.hw_ready || !u.configured || !u.dtr || u.failed) {
		u.hw_ready = false;
		cnt_delay_us(150000);
		if (zorn_cdc_hw_init() == 0) {
			uint64_t enum_deadline = cnt_now() + freq * 8ull;
			while (!u.failed && !(u.configured && u.dtr)) {
				zorn_cdc_service_once();
				if ((int64_t)(cnt_now() - enum_deadline) >= 0) {
					break;
				}
				cnt_delay_us(200);
			}
		}
	}
	if (u.hw_ready && u.configured && u.dtr && !u.failed) {
		uint64_t deadline = cnt_now() + freq * 10ull;
		uint64_t drained_since = 0;
		while (!u.failed) {
			zorn_cdc_service_once();
			uint64_t now = cnt_now();
			if ((int64_t)(now - deadline) >= 0) {
				break;
			}
			if (!u.busy[3] &&
			    zorn_log_r == __atomic_load_n(&zorn_log_w, __ATOMIC_ACQUIRE)) {
				if (!drained_since) {
					drained_since = now;
				} else if ((now - drained_since) >= freq / 2ull) {
					break;
				}
			} else {
				drained_since = 0;
			}
			cnt_delay_us(200);
		}
	}
	zorn_psci_reset();
}
