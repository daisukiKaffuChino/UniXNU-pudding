/*
 * Pudding (Xiaomi 17, SM8850) hardware buttons driver.
 * Ported from data-a-live bsd/dev/fuxi_keys.c (SM8850 SPMI arbiter v8 + TLMM GPIO 101).
 *
 *   Power    PMK8850 SID 0, pon_hlos@1300 RT_STS 0x1310 bit 7 (KPDPWR_N_SET)
 *   Vol down PMK8850 SID 0, pon_hlos@1300 RT_STS 0x1310 bit 6 (RESIN_N_SET)
 *   Vol up   TLMM GPIO 101 (active low), real TLMM base 0x0f100000 -> 0x0f165000
 *
 * Read-only on hardware (only observer EXT_READL commands). Feeds PuddingButtonsHid
 * via pudding_hid_send_buttons(mask): bit 1 = Power, bit 2 = Vol+, bit 3 = Vol-.
 */
#include <sys/param.h>
#include <sys/systm.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
#include <stdarg.h>

extern vm_offset_t ml_io_map(vm_offset_t, vm_size_t);
extern kern_return_t thread_terminate(thread_t);
extern void pudding_fbcon_mark(const char *);
extern int pudding_hid_send_buttons(uint32_t mask);
extern void pudding_cpu_input_boost(void);
void pudding_keys_init(void);

#define PK_CORE_PA     0x0c400000u
#define PK_MAP_PA      0x0c403000u
#define PK_OWN_PA      0x0c42a000u
#define PK_OBS_PA      0x0c4c0000u   /* EE 0 */
#define PK_TLMM_GPIO   0x0f165000u   /* 0x0f100000 + 0x1000 * 101 */
#define PK_MAX_APIDS   8192u
#define PK_PON_PPID    0x013u        /* SID 0, 0x13xx */
#define PK_PON_RT      0x10u
#define PK_PON_PWR     0x80u
#define PK_PON_RESIN   0x40u
#define PK_NO_APID     0xffffu

static vm_offset_t pk_core, pk_map, pk_own, pk_obs, pk_tlmm;
static uint16_t pk_pon_apid = PK_NO_APID;
static uint32_t pk_last_status;
static uint32_t pk_polls;
static uint32_t pk_edge_logs;
static bool pk_started;
static int pk_chan;

static void
pk_log(const char *fmt, ...)
{
	char buf[192];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	if (n > 0) {
		pudding_fbcon_mark(buf);
	}
}

static uint32_t
pk_rd(vm_offset_t base, uint32_t off)
{
	uint32_t v = *(volatile uint32_t *)(base + off);
	__asm__ volatile("dmb oshld" ::: "memory");
	return v;
}

static bool
pk_spmi_read(uint16_t apid, uint8_t reg, uint8_t *out)
{
	if (apid == PK_NO_APID) {
		return false;
	}
	uint32_t off = 0x20u * apid;
	uint32_t cmd = (1u << 27) | ((uint32_t)reg << 4); /* EXT_READL, 1 byte */
	__asm__ volatile("dmb oshst" ::: "memory");
	*(volatile uint32_t *)(pk_obs + off) = cmd;
	__asm__ volatile("dsb osh" ::: "memory");
	for (unsigned i = 0; i < 1000; ++i) {
		pk_last_status = pk_rd(pk_obs, off + 0x08u);
		if (pk_last_status & 1u) {
			if (pk_last_status & 0x0eu) {
				return false;
			}
			*out = (uint8_t)pk_rd(pk_obs, off + 0x18u);
			return true;
		}
		delay(1);
	}
	return false;
}

static void
pk_sleep(unsigned ms)
{
	uint64_t deadline = 0;
	clock_interval_to_deadline(ms, NSEC_PER_MSEC, &deadline);
	(void)assert_wait_deadline(&pk_chan, THREAD_UNINT, deadline);
	thread_block(THREAD_CONTINUE_NULL);
}

static uint16_t
pk_find_apid(uint16_t ppid, uint32_t count, unsigned *owner_out)
{
	uint16_t found = PK_NO_APID;
	unsigned found_owner = 7;
	for (uint32_t i = 0; i < count; ++i) {
		uint32_t map = pk_rd(pk_map, 4u * i);
		if (map == 0 || (map & 0x1fffu) != ppid) {
			continue;
		}
		unsigned owner = pk_rd(pk_own, 4u * i) & 7u;
		if (found == PK_NO_APID || owner == 0) {
			found = (uint16_t)i;
			found_owner = owner;
		}
	}
	*owner_out = found_owner;
	return found;
}

static bool
pk_setup(uint32_t mask)
{
	pk_core = ml_io_map(PK_CORE_PA, 0x1000);
	pk_map = ml_io_map(PK_MAP_PA, 0x8000);
	pk_own = ml_io_map(PK_OWN_PA, 0x8000);
	pk_obs = ml_io_map(PK_OBS_PA, 0x40000);
	pk_tlmm = ml_io_map(PK_TLMM_GPIO, 0x1000);
	if (!pk_core || !pk_map || !pk_own || !pk_obs || !pk_tlmm) {
		pk_log("[PUKEY] MMIO mapping failed\n");
		return false;
	}
	if (mask & 1u) {
		uint32_t version = pk_rd(pk_core, 0);
		uint32_t count = pk_rd(pk_core, 4) & 0x1fffu;
		if (version < 0x80000000u || count == 0 || count > PK_MAX_APIDS) {
			pk_log("[PUKEY] unexpected SPMI ver=0x%x apids=%u\n", version, count);
		} else {
			unsigned owner = 7;
			pk_pon_apid = pk_find_apid(PK_PON_PPID, count, &owner);
			uint8_t ptype = 0, psub = 0, pon = 0;
			bool pok = pk_spmi_read(pk_pon_apid, 0x04, &ptype) &&
			    pk_spmi_read(pk_pon_apid, 0x05, &psub) &&
			    pk_spmi_read(pk_pon_apid, PK_PON_RT, &pon);
			pk_log("[PUKEY] spmi v=0x%x pon_apid=%u/ee%u ok=%d type=0x%x/0x%x rt=0x%x\n",
			    version, pk_pon_apid, owner, pok ? 1 : 0, ptype, psub, pon);
			if (!pok) {
				pk_pon_apid = PK_NO_APID;
			}
		}
	}
	if (mask & 2u) {
		uint32_t ctl = pk_rd(pk_tlmm, 0x0), io = pk_rd(pk_tlmm, 0x4);
		pk_log("[PUKEY] gpio101 ctl=0x%x io=0x%x\n", ctl, io);
		if ((ctl & 0x3cu) != 0 || (ctl & 0x200u)) {
			pk_log("[PUKEY] gpio101 not input; vol+ disabled\n");
			pk_tlmm = 0;
		}
	} else {
		pk_tlmm = 0;
	}
	if (pk_pon_apid == PK_NO_APID && !pk_tlmm) {
		return false;
	}
	pk_log("[PUKEY] polling 20ms power=%d vol+=%d vol-=%d\n",
	    pk_pon_apid != PK_NO_APID ? 1 : 0,
	    pk_tlmm != 0 ? 1 : 0,
	    pk_pon_apid != PK_NO_APID ? 1 : 0);
	return true;
}

static void
pk_thread(void *arg, wait_result_t result)
{
	static const char *names[3] = { "power", "vol+", "vol-" };
	int state[3] = { 0, 0, 0 }, last[3] = { 0, 0, 0 };
	uint32_t mask = 3u;
	unsigned errors = 0;
	(void)arg;
	(void)result;

	(void)PE_parse_boot_argn("pudding_keys", &mask, sizeof(mask));
	pk_sleep(2000);
	if (!pk_setup(mask)) {
		goto out;
	}
	for (;;) {
		uint8_t pon = 0;
		++pk_polls;
		bool pok = (pk_pon_apid != PK_NO_APID) && pk_spmi_read(pk_pon_apid, PK_PON_RT, &pon);
		bool gok = pk_tlmm != 0;
		bool up = gok && ((pk_rd(pk_tlmm, 0x4) & 1u) == 0);
		bool ok[3] = { pok, gok, pok };
		int now[3] = { !!(pon & PK_PON_PWR), up ? 1 : 0, !!(pon & PK_PON_RESIN) };
		if ((pk_pon_apid != PK_NO_APID && !pok)) {
			if ((errors++ % 250u) == 0) {
				pk_log("[PUKEY] read err st=0x%x\n", pk_last_status);
			}
		} else {
			errors = 0;
		}
		bool changed = false;
		for (int k = 0; k < 3; ++k) {
			if (ok[k] && now[k] == last[k] && now[k] != state[k]) {
				state[k] = now[k];
				changed = true;
				if (pk_edge_logs < 32u) {
					++pk_edge_logs;
					pk_log("[PUKEY] %s %s\n", names[k], state[k] ? "down" : "up");
				}
			}
			if (ok[k]) {
				last[k] = now[k];
			}
		}
		if (changed) {
			pudding_cpu_input_boost();
			uint32_t hid_mask = (state[0] ? (1u << 1) : 0u) |
			    (state[1] ? (1u << 2) : 0u) |
			    (state[2] ? (1u << 3) : 0u);
			(void)pudding_hid_send_buttons(hid_mask);
		}
		pk_sleep(20);
	}
out:
	pk_log("[PUKEY] stopped\n");
	(void)thread_terminate(current_thread());
	thread_block(THREAD_CONTINUE_NULL);
}

void
pudding_keys_init(void)
{
	uint32_t mask = 3u;
	thread_t thread;
	if (pk_started) {
		return;
	}
	pk_started = true;
	(void)PE_parse_boot_argn("pudding_keys", &mask, sizeof(mask));
	if (!mask) {
		pk_log("[PUKEY] disabled\n");
		return;
	}
	if (kernel_thread_start(pk_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	} else {
		pk_log("[PUKEY] thread start failed\n");
	}
}
