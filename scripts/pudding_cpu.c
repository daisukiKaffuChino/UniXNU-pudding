/*
 * Pudding (Xiaomi 17, SM8850) CPU performance & SMP status driver.
 * Ported from data-a-live bsd/dev/pandora_cpu.c (patches 0200-0205, 0213, 0312).
 *
 * Verified against Pudding vendor DTB (dt-out/pudding-0.dts):
 *   qcom,pdp0@19980000  SCMI mailbox tx doorbell (domain 0: cores 0-5, 384 MHz - 3.63 GHz)
 *   qcom,pdp1@1a980000  SCMI mailbox tx doorbell / fast channel (domain 1: cores 6-7, 768 MHz - 4.40 GHz)
 *   pdp-sram@81f08000   SCMI shared memory (rx +0x000, tx +0x100)
 *   tsens1@0xc22a000    CPU cluster 0 junction sensors (0..11)
 *   tsens3@0xc22c000    CPU cluster 1 junction sensors (0..3)
 *   tsens5@0xc22e000    GPU (0..10) + DDR (11) junction sensors
 *
 * Boot-arg pudding_cpu (default 2; 0 = off, 1 = probe only, 2 = dynamic SCMI governor + TSENS):
 *   - Probes SCMI performance protocol 0x13 & fast channels (message 0xb)
 *   - Runs 16 ms schedutil-style governor with 600 ms touch/key input boost
 *   - Enforces TSENS thermal throttling (105 C step-down, 114 C core hotplug, 118 C min clock)
 *   - Logs [PUSMP] 8-core online/timer/IPI summary & [PUCPU] status to the pinned UFS log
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
extern void IOSleep(unsigned int milliseconds);
extern processor_t thread_bind(processor_t processor);
extern processor_t cpu_to_processor(int cpu);
extern kern_return_t thread_terminate(thread_t thread);
extern bool pudding_cpu_started(int cpu);
extern uint64_t pudding_cpu_idle_mach(int cpu);
extern void pudding_cpu_recommend(uint64_t cores);
extern void pudding_fbcon_mark(const char *);

/* ArmCpu SMP telemetry globals (libArmCpu.a). */
extern volatile uint32_t armcpu_smp_requested, armcpu_smp_running, armcpu_smp_conduit;
extern volatile uint32_t armcpu_smp_step[8], armcpu_smp_seen_mpidr[8], armcpu_smp_fail[8];
extern volatile int32_t armcpu_smp_psci_rc[8];
extern volatile uint32_t armcpu_core_timer[8], armcpu_core_sgi[8];
extern volatile uint64_t armcpu_ipi_sent, armcpu_ipi_interrupts;

void pudding_cpu_init(void);
void pudding_cpu_input_boost(void);

#define PDP_MBOX_TX_PA          0x19980000ull
#define PDP_MBOX_TX_CMD(ch)     (0x100u + (ch) * 8u + 4u)
#define PDP1_MBOX_TX_PA         0x1a980000ull
#define PDP_SHMEM_PA            0x81f08000ull
#define PDP_SHMEM_TX            0x100u
#define PDP_SHMEM_SIZE          0x80u
#define SCMI_PROTO_PERF         0x13u
#define SCMI_FREE               0x1u
#define SCMI_ERROR              0x2u
#define CPU_IOS_RAM_PA          0x8c0000000ull

#define T_HAL                   850     /* 85.0 C: step down frequency for handheld comfort */
#define T_HAL_HYST              50      /* 80.0 C: recover ceiling */
#define T_PLUG                  950     /* 95.0 C: thermally offline non-boot cores */
#define T_PLUG_HYST             60      /* 89.0 C: bring cores back */
#define T_PAUSE                 1000    /* 100.0 C: drop to minimum OPP */

static vm_offset_t cpu_mbox, cpu_mbox1, cpu_shmem;
static uint32_t cpu_token;
static uint32_t cpu_log_count;
static volatile uint64_t cpu_boost_until;
static bool cpu_started_once;

static void
cpu_log(const char *fmt, ...)
{
	if (cpu_log_count >= 160u) {
		return;
	}
	++cpu_log_count;
	char buf[224];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	if (n > 0) {
		pudding_fbcon_mark(buf);
	}
}

static inline uint32_t
rd32(vm_offset_t base, uint32_t off)
{
	const uint32_t v = *(volatile uint32_t *)(base + off);
	__asm__ volatile ("dsb ld" ::: "memory");
	return v;
}

static inline void
wr32(vm_offset_t base, uint32_t off, uint32_t v)
{
	__asm__ volatile ("dsb st" ::: "memory");
	*(volatile uint32_t *)(base + off) = v;
}

void
pudding_cpu_input_boost(void)
{
	uint64_t span = 0;
	nanoseconds_to_absolutetime(600ULL * NSEC_PER_MSEC, &span);
	__atomic_store_n(&cpu_boost_until, mach_absolute_time() + span, __ATOMIC_RELAXED);
}

static void
log_smp_status(const char *when)
{
	unsigned online = 0;
	for (int c = 0; c < 8; c++) {
		if (pudding_cpu_started(c)) {
			online++;
		}
	}
	cpu_log("[PUSMP] %s req=%u run=%u online=%u conduit=%u steps=%u,%u,%u,%u,%u,%u,%u,%u fail=%u,%u,%u,%u,%u,%u,%u,%u\n",
	    when, armcpu_smp_requested, armcpu_smp_running, online, armcpu_smp_conduit,
	    armcpu_smp_step[0], armcpu_smp_step[1], armcpu_smp_step[2], armcpu_smp_step[3],
	    armcpu_smp_step[4], armcpu_smp_step[5], armcpu_smp_step[6], armcpu_smp_step[7],
	    armcpu_smp_fail[0], armcpu_smp_fail[1], armcpu_smp_fail[2], armcpu_smp_fail[3],
	    armcpu_smp_fail[4], armcpu_smp_fail[5], armcpu_smp_fail[6], armcpu_smp_fail[7]);
	cpu_log("[PUSMP] %s psci=%d,%d,%d,%d,%d,%d,%d ipi=%llu/%llu tmr=%u,%u,%u,%u,%u,%u,%u,%u sgi=%u,%u,%u,%u,%u,%u,%u,%u\n",
	    when,
	    armcpu_smp_psci_rc[1], armcpu_smp_psci_rc[2], armcpu_smp_psci_rc[3], armcpu_smp_psci_rc[4],
	    armcpu_smp_psci_rc[5], armcpu_smp_psci_rc[6], armcpu_smp_psci_rc[7],
	    (unsigned long long)armcpu_ipi_sent, (unsigned long long)armcpu_ipi_interrupts,
	    armcpu_core_timer[0], armcpu_core_timer[1], armcpu_core_timer[2], armcpu_core_timer[3],
	    armcpu_core_timer[4], armcpu_core_timer[5], armcpu_core_timer[6], armcpu_core_timer[7],
	    armcpu_core_sgi[0], armcpu_core_sgi[1], armcpu_core_sgi[2], armcpu_core_sgi[3],
	    armcpu_core_sgi[4], armcpu_core_sgi[5], armcpu_core_sgi[6], armcpu_core_sgi[7]);
}

static int
scmi_call(uint32_t proto, uint32_t msg, const uint32_t *in, uint32_t nin, uint32_t *out, uint32_t maxout,
    uint32_t *nout)
{
	const vm_offset_t sh = cpu_shmem + PDP_SHMEM_TX;
	uint64_t deadline = 0;
	*nout = 0;
	clock_interval_to_deadline(30, NSEC_PER_MSEC, &deadline);
	while (!(rd32(sh, 0x4) & SCMI_FREE)) {
		if (mach_absolute_time() > deadline) {
			return -1;
		}
	}
	const uint32_t token = (++cpu_token) & 0x3ffu;
	wr32(sh, 0x4, 0);
	wr32(sh, 0x10, 0);
	wr32(sh, 0x14, 4 + nin * 4);
	wr32(sh, 0x18, (msg & 0xffu) | ((proto & 0xffu) << 10) | (token << 18));
	for (uint32_t i = 0; i < nin; i++) {
		wr32(sh, 0x1c + i * 4, in[i]);
	}
	__asm__ volatile ("dsb sy" ::: "memory");
	wr32(cpu_mbox, PDP_MBOX_TX_CMD(0), token | 1u);
	clock_interval_to_deadline(50, NSEC_PER_MSEC, &deadline);
	for (;;) {
		const uint32_t st = rd32(sh, 0x4);
		if ((st & (SCMI_FREE | SCMI_ERROR)) && ((rd32(sh, 0x18) >> 18) & 0x3ffu) == token) {
			if (st & SCMI_ERROR) {
				return -3;
			}
			break;
		}
		if (mach_absolute_time() > deadline) {
			return -2;
		}
	}
	uint32_t len = rd32(sh, 0x14);
	uint32_t words = len >= 4 ? (len - 4) / 4 : 0;
	if (words > (PDP_SHMEM_SIZE - 0x1c) / 4) {
		words = (PDP_SHMEM_SIZE - 0x1c) / 4;
	}
	for (uint32_t i = 0; i < words && i < maxout; i++) {
		out[i] = rd32(sh, 0x1c + i * 4);
	}
	*nout = words < maxout ? words : maxout;
	return 0;
}

static uint32_t
cpu_clock_mhz(void)
{
	uint64_t span = 0, start, now, x = 1, rounds = 0;
	nanoseconds_to_absolutetime(10 * NSEC_PER_MSEC, &span);
	start = mach_absolute_time();
	do {
		for (int i = 0; i < 1000; i++) {
			__asm__ volatile (
			    "add %0, %0, #1\n add %0, %0, #1\n add %0, %0, #1\n add %0, %0, #1\n"
			    "add %0, %0, #1\n add %0, %0, #1\n add %0, %0, #1\n add %0, %0, #1\n"
			    "add %0, %0, #1\n add %0, %0, #1\n add %0, %0, #1\n add %0, %0, #1\n"
			    "add %0, %0, #1\n add %0, %0, #1\n add %0, %0, #1\n add %0, %0, #1\n"
			    : "+r"(x));
		}
		rounds += 1000;
		now = mach_absolute_time();
	} while (now - start < span);
	uint64_t ns = 0;
	absolutetime_to_nanoseconds(now - start, &ns);
	return ns ? (uint32_t)(rounds * 16 * 1000 / ns) : 0;
}

static uint32_t
cpu_clock_on(int cpu)
{
	if (!pudding_cpu_started(cpu)) {
		return 0;
	}
	processor_t p = cpu_to_processor(cpu);
	if (p == PROCESSOR_NULL) {
		return 0;
	}
	thread_bind(p);
	thread_block(THREAD_CONTINUE_NULL);
	const uint32_t mhz = cpu_clock_mhz();
	thread_bind(PROCESSOR_NULL);
	thread_block(THREAD_CONTINUE_NULL);
	return mhz;
}

static const uint32_t cpu_khz0[] = {
	384000, 537600, 691200, 787200, 883200, 998400, 1113600, 1228800, 1324800, 1440000,
	1555200, 1670400, 1785600, 1900800, 1996800, 2112000, 2227200, 2361600, 2496000, 2611200,
	2745600, 2899200, 3033600, 3187200, 3302400, 3398400, 3513600, 3628800
};
static const uint32_t cpu_khz1[] = {
	768000, 883200, 1017600, 1132800, 1267200, 1382400, 1497600, 1632000, 1747200, 1862400,
	1977600, 2112000, 2227200, 2438400, 2668800, 2880000, 3129600, 3398400, 3648000, 3763200,
	3859200, 3974400, 4070400, 4185600, 4262400, 4339200, 4396800
};

struct cpu_domain {
	const uint32_t *khz;
	uint32_t levels, first, count;
	uint32_t level, top, fixed;
	uint32_t down_windows, want_max_down, changes, set_errors;
	uint64_t busy_sum, khz_sum, windows;
	int method;
	uint32_t floor, quiet;
	vm_offset_t fast, fast_db;
	uint64_t fast_db_set, fast_db_keep;
};

static struct cpu_domain cpu_dom[2] = {
	{ cpu_khz0, sizeof(cpu_khz0) / 4, 0, 6, 0, 27, ~0u, 0, 0, 0, 0, 0, 0, 0, -1, 11, 0, 0, 0, 0, 0 },
	{ cpu_khz1, sizeof(cpu_khz1) / 4, 6, 2, 0, 26, ~0u, 0, 0, 0, 0, 0, 0, 0, -1,  8, 0, 0, 0, 0, 0 },
};
static uint64_t cpu_busy_sum[8];

static int
cpu_set_level_via(uint32_t d, uint32_t level, int method)
{
	struct cpu_domain *dm = &cpu_dom[d];
	uint32_t in[3] = { d, level, level }, out[4], n = 0;
	int r;
	switch (method) {
	case 2:
		if (!dm->fast) {
			return -5;
		}
		*(volatile uint32_t *)dm->fast = level;
		__asm__ volatile ("dsb sy" ::: "memory");
		if (dm->fast_db) {
			const uint32_t keep = *(volatile uint32_t *)dm->fast_db & (uint32_t)dm->fast_db_keep;
			*(volatile uint32_t *)dm->fast_db = keep | (uint32_t)dm->fast_db_set;
		}
		return 0;
	case 3:
		r = scmi_call(SCMI_PROTO_PERF, 0x5, in, 3, out, 4, &n);
		return r ? r : (n ? (int)out[0] : -4);
	default:
		r = scmi_call(SCMI_PROTO_PERF, 0x7, in, 2, out, 4, &n);
		if (!r && method == 1 && cpu_mbox1) {
			wr32(cpu_mbox1, PDP_MBOX_TX_CMD(0), 1u);
		}
		return r ? r : (n ? (int)out[0] : -4);
	}
}

static int
cpu_set_level(uint32_t d, uint32_t level)
{
	return cpu_set_level_via(d, level, cpu_dom[d].method < 0 ? 0 : cpu_dom[d].method);
}

static uint32_t
cpu_get(uint32_t d, uint32_t msg, uint32_t word)
{
	uint32_t in[1] = { d }, out[8], n = 0;
	return (!scmi_call(SCMI_PROTO_PERF, msg, in, 1, out, 8, &n) && n > word && (int)out[0] == 0) ? out[word] : ~0u;
}

static void
cpu_fast_channel(uint32_t d, uint32_t msg)
{
	struct cpu_domain *dm = &cpu_dom[d];
	uint32_t in[2] = { d, msg }, out[16], n = 0;
	const int r = scmi_call(SCMI_PROTO_PERF, 0xb, in, 2, out, 16, &n);
	if (r || n < 6 || out[0] != 0 || msg != 0x7) {
		cpu_log("[PUCPU] d%u fastchan err=%d n=%u st=%d\n", d, r, n, n ? (int)out[0] : -1);
		return;
	}
	const uint64_t chan = ((uint64_t)out[4] << 32) | out[3];
	const uint64_t db = n > 7 ? (((uint64_t)out[7] << 32) | out[6]) : 0;
	if (chan && chan < CPU_IOS_RAM_PA && out[5] >= 4) {
		const vm_offset_t page = ml_io_map(chan & ~0xfffull, 0x1000);
		dm->fast = page ? page + (chan & 0xfff) : 0;
	}
	if (db && db < CPU_IOS_RAM_PA && (out[1] & 0x1u)) {
		const vm_offset_t page = ml_io_map(db & ~0xfffull, 0x1000);
		dm->fast_db = page ? page + (db & 0xfff) : 0;
		dm->fast_db_set = n > 9 ? (((uint64_t)out[9] << 32) | out[8]) : 1;
		dm->fast_db_keep = n > 11 ? (((uint64_t)out[11] << 32) | out[10]) : 0;
	}
	cpu_log("[PUCPU] d%u fast=0x%llx(%d) db=0x%llx(%d)\n", d,
	    (unsigned long long)chan, dm->fast ? 1 : 0, (unsigned long long)db, dm->fast_db ? 1 : 0);
}

static bool
cpu_try(uint32_t d, uint32_t level, int method)
{
	const int r = cpu_set_level_via(d, level, method);
	IOSleep(20);
	const uint32_t fw = cpu_get(d, 0x8, 1);
	return r == 0 && fw == level;
}

static bool
cpu_scmi_probe(void)
{
	uint32_t out[32], n = 0;
	cpu_mbox = ml_io_map(PDP_MBOX_TX_PA, 0x1000);
	cpu_shmem = ml_io_map(PDP_SHMEM_PA, 0x1000);
	if (!cpu_mbox || !cpu_shmem) {
		cpu_log("[PUCPU] SCMI map failed\n");
		return false;
	}
	int r = scmi_call(SCMI_PROTO_PERF, 0x0, NULL, 0, out, 32, &n);
	if (r || n < 2) {
		cpu_log("[PUCPU] SCMI version err=%d n=%u\n", r, n);
		return false;
	}
	const uint32_t ver = out[1];
	r = scmi_call(SCMI_PROTO_PERF, 0x1, NULL, 0, out, 32, &n);
	const uint32_t domains = (!r && n >= 2) ? (out[1] & 0xffffu) : 0;
	cpu_log("[PUCPU] SCMI ver=0x%x domains=%u d0_lvl=%u d1_lvl=%u\n",
	    ver, domains, cpu_get(0, 0x8, 1), cpu_get(1, 0x8, 1));
	return domains >= 2;
}

static void
cpu_check_levels(void)
{
	cpu_mbox1 = ml_io_map(PDP1_MBOX_TX_PA, 0x1000);
	(void)cpu_try(0, cpu_dom[0].top, 0);
	cpu_dom[0].method = cpu_try(0, 0, 0) ? 0 : -1;
	cpu_fast_channel(0, 0x7);
	cpu_fast_channel(1, 0x7);
	if (cpu_dom[0].method == 0 && cpu_dom[0].fast && cpu_try(0, 5, 2)) {
		cpu_dom[0].method = 2;
	}
	struct cpu_domain *d1 = &cpu_dom[1];
	const uint32_t back = cpu_get(1, 0x8, 1);
	if (cpu_try(1, d1->top, 0)) {
		d1->method = 0;
	} else if (cpu_try(1, 20, 1)) {
		d1->method = 1;
	} else if (d1->fast && cpu_try(1, 14, 2)) {
		d1->method = 2;
	} else if (cpu_try(1, 10, 3)) {
		d1->method = 3;
	}
	if (d1->method != 3) {
		uint32_t in[3] = { 1, 28, 0 }, out[4], n = 0;
		(void)scmi_call(SCMI_PROTO_PERF, 0x5, in, 3, out, 4, &n);
	}
	if (d1->method < 0 && back != ~0u) {
		(void)cpu_set_level_via(1, back, 0);
	}
	cpu_log("[PUCPU] methods d0=%d d1=%d clk0=%uMHz clk6=%uMHz\n",
	    cpu_dom[0].method, d1->method, cpu_clock_on(0), cpu_clock_on(6));
}

/* ---- TSENS junction temperature monitoring & thermal throttling ---- */
static const struct {
	uint64_t tm;
	uint32_t first, count;
} cpu_tsens[3] = {
	{ 0xc22a000ull, 0, 12 }, /* tsens1: cores 0-5 */
	{ 0xc22c000ull, 0,  4 }, /* tsens3: cores 6-7 */
	{ 0xc22e000ull, 0, 12 }, /* tsens5: gpu + ddr */
};
static vm_offset_t cpu_tsens_va[3];
static uint32_t cpu_tcap[2] = { ~0u, ~0u };
static uint64_t cpu_t_out;

static int32_t
cpu_temp_of(uint32_t g, uint32_t first, uint32_t count)
{
	int32_t best = INT32_MIN;
	if (!cpu_tsens_va[g]) {
		return best;
	}
	for (uint32_t s = first; s < first + count; s++) {
		const uint32_t v = rd32(cpu_tsens_va[g], 0xa0 + s * 4);
		if (!(v & (1u << 21))) {
			continue;
		}
		const int32_t t = (int32_t)(v << 20) >> 20;
		if (t > best) {
			best = t;
		}
	}
	return best;
}

static void
cpu_thermal_init(void)
{
	for (uint32_t g = 0; g < 3; g++) {
		cpu_tsens_va[g] = ml_io_map(cpu_tsens[g].tm, 0x1000);
	}
}

static void
cpu_thermal_step(int32_t hot_out[2])
{
	int32_t hot[2] = { INT32_MIN, INT32_MIN };
	uint64_t out = cpu_t_out;
	bool pause[2] = { false, false };
	for (int c = 0; c < 8; c++) {
		int32_t t = c < 6 ? cpu_temp_of(0, 2 * (uint32_t)c, 2) : cpu_temp_of(1, 2 * (uint32_t)(c - 6), 2);
		if (t == INT32_MIN) {
			continue;
		}
		const int d = c < 6 ? 0 : 1;
		if (t > hot[d]) {
			hot[d] = t;
		}
		if (c != 0 && t >= T_PLUG) {
			out |= 1ull << c;
		} else if (t < T_PLUG - T_PLUG_HYST) {
			out &= ~(1ull << c);
		}
		if (t >= T_PAUSE) {
			pause[d] = true;
		}
	}
	for (uint32_t d = 0; d < 2; d++) {
		const struct cpu_domain *dm = &cpu_dom[d];
		uint32_t cap = cpu_tcap[d];
		if (pause[d]) {
			cap = 0;
		} else if (hot[d] != INT32_MIN && hot[d] >= T_HAL) {
			const uint32_t from = cap < dm->level ? cap : dm->level;
			cap = from ? from - 1 : 0;
		} else if (hot[d] != INT32_MIN && hot[d] < T_HAL - T_HAL_HYST && cap != ~0u) {
			cap = cap + 1 >= dm->top ? ~0u : cap + 1;
		}
		cpu_tcap[d] = cap;
	}
	if (out != cpu_t_out) {
		pudding_cpu_recommend(~out & 0xffull);
		cpu_t_out = out;
		cpu_log("[PUCPU] thermal hotplug mask=0x%llx\n", (unsigned long long)out);
	}
	if (hot_out) {
		hot_out[0] = hot[0];
		hot_out[1] = hot[1];
	}
}

static void
cpu_governor(void)
{
	uint64_t idle[8] = { 0 };
	uint64_t thirty = 0;
	nanoseconds_to_absolutetime(30000ULL * NSEC_PER_MSEC, &thirty);
	cpu_thermal_init();

	for (uint32_t d = 0; d < 2; d++) {
		struct cpu_domain *dm = &cpu_dom[d];
		const uint32_t top = cpu_get(d, 0x3, 4); /* sustained level */
		if (top != ~0u && top < dm->levels) {
			dm->top = top;
		}
		if (dm->method < 0) {
			const uint32_t cur = cpu_get(d, 0x8, 1);
			dm->fixed = cur != ~0u && cur < dm->levels ? cur : 0;
			dm->level = dm->fixed;
			continue;
		}
		dm->level = dm->top;
		const int r = cpu_set_level(d, dm->level);
		cpu_log("[PUCPU] gov d%u cpus=%u-%u cap=%u(%uMHz) rc=%d\n",
		    d, dm->first, dm->first + dm->count - 1, dm->top, dm->khz[dm->top] / 1000, r);
	}
	for (int c = 0; c < 8; c++) {
		idle[c] = pudding_cpu_idle_mach(c);
	}
	uint64_t stamp = mach_absolute_time();
	uint64_t last_log = stamp;
	int32_t hot[2] = { 0, 0 };
	uint32_t log_ticks = 0;

	for (uint64_t round = 0;; round++) {
		IOSleep(16);
		const uint64_t now = mach_absolute_time();
		const uint64_t span = now - stamp;
		stamp = now;
		uint32_t busy_pm[8];
		for (int c = 0; c < 8; c++) {
			if (!pudding_cpu_started(c)) {
				busy_pm[c] = 0;
				continue;
			}
			const uint64_t cur = pudding_cpu_idle_mach(c), di = cur - idle[c];
			idle[c] = cur;
			busy_pm[c] = span ? (uint32_t)(di >= span ? 0 : 1000 - di * 1000 / span) : 0;
			cpu_busy_sum[c] += busy_pm[c];
		}
		if (round % 6 == 0) {
			cpu_thermal_step(hot);
		}
		const bool boosted = now < __atomic_load_n(&cpu_boost_until, __ATOMIC_RELAXED);
		for (uint32_t d = 0; d < 2; d++) {
			struct cpu_domain *dm = &cpu_dom[d];
			uint32_t busy = 0;
			for (uint32_t c = dm->first; c < dm->first + dm->count; c++) {
				if (busy_pm[c] > busy) {
					busy = busy_pm[c];
				}
			}
			dm->busy_sum += busy;
			dm->khz_sum += dm->khz[dm->level];
			dm->windows++;
			if (dm->fixed != ~0u) {
				continue;
			}
			uint64_t need = (uint64_t)dm->khz[dm->level] * busy * 5 / 4 / 1000;
			if (busy >= 900 && need < 2ull * dm->khz[dm->level]) {
				need = 2ull * dm->khz[dm->level];
			}
			dm->quiet = busy < 100 ? dm->quiet + 1 : 0;
			const uint32_t top = cpu_tcap[d] < dm->top ? cpu_tcap[d] : dm->top;
			uint32_t floor = dm->quiet >= 12 ? 0 : (dm->floor < top ? dm->floor : top);
			if (boosted && top > floor) {
				floor = top;
			}
			uint32_t want = floor;
			while (want < top && dm->khz[want] < need) {
				want++;
			}
			if (dm->level > top) {
				dm->down_windows = 0;
			} else if (want > dm->level) {
				dm->down_windows = 0;
			} else if (want < dm->level) {
				dm->want_max_down = dm->down_windows ? (want > dm->want_max_down ? want : dm->want_max_down) : want;
				if (++dm->down_windows < 4) {
					continue;
				}
				want = dm->want_max_down < top ? dm->want_max_down : top;
				dm->down_windows = 0;
			} else {
				dm->down_windows = 0;
				continue;
			}
			if (want != dm->level) {
				if (cpu_set_level(d, want) == 0) {
					dm->level = want;
					dm->changes++;
				} else if (dm->set_errors++ < 5) {
					cpu_log("[PUCPU] d%u lvl %u refused\n", d, want);
				}
			}
		}
		if (now - last_log >= thirty) {
			last_log = now;
			++log_ticks;
			uint64_t w = cpu_dom[0].windows ? cpu_dom[0].windows : 1;
			if (log_ticks <= 16u) {
				const int32_t t0 = hot[0] == INT32_MIN ? 0 : hot[0];
				const int32_t t1 = hot[1] == INT32_MIN ? 0 : hot[1];
				cpu_log("[PUCPU] t=%u busy=%llu,%llu,%llu,%llu,%llu,%llu|%llu,%llu%% d0=%uMHz(l%u,c%u) d1=%uMHz(l%u,c%u) T=%d.%d/%d.%dC\n",
				    log_ticks,
				    cpu_busy_sum[0] / w / 10, cpu_busy_sum[1] / w / 10, cpu_busy_sum[2] / w / 10,
				    cpu_busy_sum[3] / w / 10, cpu_busy_sum[4] / w / 10, cpu_busy_sum[5] / w / 10,
				    cpu_busy_sum[6] / w / 10, cpu_busy_sum[7] / w / 10,
				    cpu_dom[0].khz[cpu_dom[0].level] / 1000, cpu_dom[0].level, cpu_dom[0].changes,
				    cpu_dom[1].khz[cpu_dom[1].level] / 1000, cpu_dom[1].level, cpu_dom[1].changes,
				    t0 / 10, (t0 < 0 ? -t0 : t0) % 10,
				    t1 / 10, (t1 < 0 ? -t1 : t1) % 10);
				if (log_ticks == 1u || log_ticks == 3u) {
					log_smp_status("tick");
				}
			}
			for (int c = 0; c < 8; c++) {
				cpu_busy_sum[c] = 0;
			}
			for (uint32_t d = 0; d < 2; d++) {
				struct cpu_domain *dm = &cpu_dom[d];
				const uint32_t fw = cpu_get(d, 0x8, 1);
				if (fw != ~0u && fw < dm->levels && fw != dm->level) {
					dm->level = fw;
				}
				dm->busy_sum = dm->khz_sum = dm->windows = 0;
				dm->changes = 0;
			}
		}
	}
}

static void
cpu_thread(__unused void *arg, __unused wait_result_t wr)
{
	IOSleep(5000);
	log_smp_status("boot");
	const ml_topology_info_t *t = ml_get_topology_info();
	if (t) {
		cpu_log("[PUCPU] topo cpus=%u clusters=%u boot=%u\n",
		    t->num_cpus, t->num_clusters, t->boot_cpu ? t->boot_cpu->cpu_id : 0);
	}
	int mode = 2;
	(void)PE_parse_boot_argn("pudding_cpu", &mode, sizeof(mode));
	if (cpu_scmi_probe() && mode >= 2) {
		cpu_check_levels();
		cpu_governor();
	}
	(void)thread_terminate(current_thread());
	thread_block(THREAD_CONTINUE_NULL);
}

void
pudding_cpu_init(void)
{
	int mode = 2;
	thread_t thread;
	if (cpu_started_once) {
		return;
	}
	cpu_started_once = true;
	(void)PE_parse_boot_argn("pudding_cpu", &mode, sizeof(mode));
	if (mode <= 0) {
		return;
	}
	if (kernel_thread_start(cpu_thread, NULL, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	}
}
