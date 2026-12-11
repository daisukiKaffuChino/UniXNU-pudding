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
extern void clock_set_calendar_microtime(clock_sec_t secs, clock_usec_t microsecs);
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

/*
 * Batch 3A: PMK8850 SPMI v8 RTC (SID 0, rtc@6100, PPID 0x061).
 * Verified against dt-out/dtbo/dtbo-0.dts & dtbo-1.dts (compatible="qcom,pmk8350-rtc", reg=<0x6100 0x6200>).
 * Read-only: control 0x46 bit 7 = RTC running; data 0x48..0x4b little-endian seconds.
 */
int pudding_rtc_read(uint32_t *secs);
int
pudding_rtc_read(uint32_t *secs)
{
	static uint16_t rtc_apid = PK_NO_APID;
	if (!secs) {
		return -1;
	}
	if (!pk_core) {
		pk_core = ml_io_map(PK_CORE_PA, 0x1000);
	}
	if (!pk_map) {
		pk_map = ml_io_map(PK_MAP_PA, 0x8000);
	}
	if (!pk_own) {
		pk_own = ml_io_map(PK_OWN_PA, 0x8000);
	}
	if (!pk_obs) {
		pk_obs = ml_io_map(PK_OBS_PA, 0x40000);
	}
	if (!pk_core || !pk_map || !pk_own || !pk_obs) {
		return -1;
	}
	if (rtc_apid == PK_NO_APID) {
		const uint32_t ver = pk_rd(pk_core, 0);
		const uint32_t count = pk_rd(pk_core, 4) & 0x1fffu;
		unsigned owner = 0;
		if (ver < 0x80000000u || count == 0 || count > PK_MAX_APIDS) {
			return -2;
		}
		rtc_apid = pk_find_apid(0x061u, count, &owner);
		if (rtc_apid == PK_NO_APID) {
			return -3;
		}
	}
	uint8_t ctrl = 0, b[4] = {0, 0, 0, 0}, b0 = 0;
	if (!pk_spmi_read(rtc_apid, 0x46u, &ctrl)) {
		return -4;
	}
	if (!(ctrl & 0x80u)) {
		return -5;
	}
	for (int tries = 0; tries < 2; tries++) {
		for (int i = 0; i < 4; i++) {
			if (!pk_spmi_read(rtc_apid, (uint8_t)(0x48u + i), &b[i])) {
				return -4;
			}
		}
		if (!pk_spmi_read(rtc_apid, 0x48u, &b0)) {
			return -4;
		}
		if (b0 == b[0]) {
			break;
		}
	}
	*secs = (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
	return 0;
}

/*
 * Calibrated from live Xiaomi 17 (pudding) 3673e165 hardware boot:
 *   2026-12-07T18:45:09+08:00 (UTC epoch 1796640309) -> PMK8850 raw=76551 s
 *   offset = 1796640309 - 76551 = 1796563758 s.
 * Override at boot via pudding_rtc_offset=<signed seconds> (0 disables sync).
 */
#define PK_DEFAULT_RTC_OFFSET 1796563758LL

void pudding_rtc_init(void);
void
pudding_rtc_init(void)
{
	uint32_t raw = 0;
	long long offset = PK_DEFAULT_RTC_OFFSET;
	const int rc = pudding_rtc_read(&raw);
	const bool custom = PE_parse_boot_argn("pudding_rtc_offset", &offset, sizeof(offset));
	long long wall = 0;
	if (rc == 0 && offset != 0) {
		wall = (long long)raw + offset;
	} else if (rc == 0 && raw >= 1577836800u) {
		wall = (long long)raw;
	}
	if (wall >= 1577836800LL && wall < 4102444800LL) {
		clock_set_calendar_microtime((clock_sec_t)wall, 0);
	}
	pk_log("[PURTC] rc=%d raw=%u off=%lld wall=%lld src=%s\n",
	    rc, raw, offset, wall, custom ? "arg" : "cal");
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
	pudding_rtc_init();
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
