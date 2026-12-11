/*
 * Pudding (Xiaomi 17, SM8850) BQ27z561 fuel gauge driver over QUP1 SE5 GPI DMA I2C.
 * Hardware verified against dt-out/dtbo/dtbo-0.dts, dtbo-1.dts, and pudding-0.dts:
 *   - bq27z561_standlone@55: I2C addr 0x55, design capacity 0x1d88 (7560 mAh)
 *   - QUP1 SE5: i2c@a94000, GCC vote 0x52008 bits 18..21 + 27
 *   - qcom,gpi-dma@a00000: len 0x60000, ee_offset 0x10000, gpii-mask 0x1f, SE=5 proto=3
 *   - apps-smmu@15000000: SID 0xb6 (gpi-dma) and 0xa3 (qupv3_1) -> bypass/CB0
 *
 * Boot-arg: pudding_gauge=1 (default on). Polls every 20 s, voting clocks only during each read.
 */
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/errno.h>
#include <kern/clock.h>
#include <kern/locks.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
#include <pexpert/pexpert.h>
#include <stdarg.h>
#include "pudding_gpi.h"

extern vm_offset_t ml_io_map(vm_offset_t, vm_size_t);
extern kern_return_t thread_terminate(thread_t);
extern void pudding_fbcon_mark(const char *);
extern bool pudding_usb_host_connected(void);

#define PB_GCC_PA      0x00152000u
#define PB_GCC_LEN     0x1000u
#define PB_VOTE_OFF    0x008u
#define PB_VOTE_BITS   ((0xfu << 18) | (1u << 27))
#define PB_SMMU_PA     0x15000000u
#define PB_GPI_PA      0x00a00000u
#define PB_GPI_LEN     0x60000u
#define PB_GPI_EE      0x10000u
#define PB_GAUGE_ADDR  0x55u
#define PB_DESIGN_MAH  7560
#define PB_PERIOD_MS   3000u

struct pudding_battery_info {
	bool    valid;
	int32_t soc;            /* 0..100 % */
	int32_t voltage_mv;
	int32_t current_ma;     /* >0 charging, <0 discharging */
	int32_t temp_dc;        /* 0.1 C (e.g. 315 = 31.5 C) */
	int32_t rem_mah;
	int32_t full_mah;
	int32_t design_mah;
	int32_t cycles;
	int32_t health;
	uint16_t flags;         /* BatteryStatus; bit 5 (0x20) = FC */
	bool    charging;
	bool    external;
	bool    full;
};

static LCK_GRP_DECLARE(pb_grp, "pudding_batt");
static LCK_MTX_DECLARE(pb_lock, &pb_grp);
static struct pudding_battery_info pb_state;
static vm_offset_t pb_gcc;
static PuddingGpi pb_gpi;
static bool pb_started;
static int pb_chan;

static void
pb_log(const char *fmt, ...)
{
	char buf[224];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	if (n > 0) {
		pudding_fbcon_mark(buf);
	}
}

static uint32_t
pb_rd(vm_offset_t base, uint32_t off)
{
	uint32_t v = *(volatile uint32_t *)(base + off);
	__asm__ volatile("dmb oshld" ::: "memory");
	return v;
}

static void
pb_wr(vm_offset_t base, uint32_t off, uint32_t v)
{
	__asm__ volatile("dmb oshst" ::: "memory");
	*(volatile uint32_t *)(base + off) = v;
	__asm__ volatile("dsb osh" ::: "memory");
}

static void
pb_smmu_ensure_passthrough(uint16_t sid)
{
	static vm_offset_t smmu;
	if (!smmu) {
		smmu = ml_io_map(PB_SMMU_PA, 0x1000u);
	}
	if (!smmu) {
		return;
	}
	uint32_t nsmr = pb_rd(smmu, 0x20u) & 0xffu;
	if (nsmr > 128u) {
		nsmr = 128u;
	}
	uint32_t free_slot = 0xffffffffu;
	for (uint32_t i = 0; i < nsmr; i++) {
		uint32_t smr = pb_rd(smmu, 0x800u + 4u * i);
		if (!(smr & 0x80000000u)) {
			if (free_slot == 0xffffffffu) {
				free_slot = i;
			}
			continue;
		}
		uint32_t mask = (smr >> 16) & 0x7fffu;
		if (((smr ^ sid) & 0x7fffu & ~mask) == 0) {
			/* Already mapped (ABL maps 0xb6/0xa3 -> CB5 or CB0). Point to CB0 (S2CR=0) if faulting. */
			uint32_t s2cr = pb_rd(smmu, 0xc00u + 4u * i);
			if (((s2cr >> 16) & 3u) == 2u) {
				pb_wr(smmu, 0xc00u + 4u * i, 0u);
			}
			return;
		}
	}
	if (free_slot != 0xffffffffu) {
		pb_wr(smmu, 0xc00u + 4u * free_slot, 0u);
		pb_wr(smmu, 0x800u + 4u * free_slot, 0x80000000u | (uint32_t)sid);
	}
}

static bool
pb_vote(uint32_t *before)
{
	if (!pb_gcc) {
		pb_gcc = ml_io_map(PB_GCC_PA, PB_GCC_LEN);
	}
	if (!pb_gcc) {
		return false;
	}
	*before = pb_rd(pb_gcc, PB_VOTE_OFF);
	pb_wr(pb_gcc, PB_VOTE_OFF, *before | PB_VOTE_BITS);
	return true;
}

static void
pb_unvote(uint32_t before)
{
	if (pb_gcc) {
		pb_wr(pb_gcc, PB_VOTE_OFF, before);
	}
}

static int
pb_read_reg(uint8_t cmd, uint16_t *out)
{
	static const PgpiI2cClock clk = {2, 5, 11, 22};
	uint8_t v[2] = {0, 0};
	int e = pudding_gpi_i2c(&pb_gpi, &clk, PB_GAUGE_ADDR, &cmd, 1, v, 2);
	if (e == 0) {
		*out = (uint16_t)v[0] | ((uint16_t)v[1] << 8);
	}
	return e;
}

static int
pb_poll_once(bool verbose)
{
	static const uint32_t order[] = {1, 0, 2, 3, 4};
	uint32_t before = 0;
	if (!pb_vote(&before)) {
		return ENOMEM;
	}
	pb_gpi.quiet = !verbose;
	int e = EBUSY;
	for (unsigned i = 0; i < sizeof(order) / sizeof(order[0]) && e == EBUSY; i++) {
		e = pudding_gpi_open(&pb_gpi, PB_GPI_PA, PB_GPI_LEN, PB_GPI_EE, order[i], 5, 3);
	}
	uint16_t v_mv = 0, i_raw = 0, t_dk = 0, soc = 0, rem = 0, full = 0, des = 0, cyc = 0, hlth = 0, flg = 0;
	if (e == 0) {
		e = pb_read_reg(0x08u, &v_mv);
		if (!e) e = pb_read_reg(0x0cu, &i_raw);
		if (!e) e = pb_read_reg(0x06u, &t_dk);
		if (!e) e = pb_read_reg(0x2cu, &soc);
		if (!e) e = pb_read_reg(0x10u, &rem);
		if (!e) e = pb_read_reg(0x12u, &full);
		if (!e) (void)pb_read_reg(0x3cu, &des);
		if (!e) (void)pb_read_reg(0x2au, &cyc);
		if (!e) (void)pb_read_reg(0x2eu, &hlth);
		if (!e) (void)pb_read_reg(0x0au, &flg);
	}
	pudding_gpi_close(&pb_gpi);
	pb_unvote(before);

	if (e == 0 && v_mv >= 2500u && v_mv <= 5200u) {
		int16_t cur = (int16_t)i_raw;
		int32_t pct = (int32_t)soc;
		if (pct < 0) pct = 0;
		if (pct > 100) pct = 100;
		bool fc = (flg & 0x20u) != 0;
		bool usb_host = pudding_usb_host_connected();
		bool ext = (cur > 15) || usb_host || (pct >= 100 && fc);
		bool chg = ext && !(pct >= 100 && fc);
		lck_mtx_lock(&pb_lock);
		pb_state.valid = true;
		pb_state.soc = pct;
		pb_state.voltage_mv = (int32_t)v_mv;
		pb_state.current_ma = (int32_t)cur;
		pb_state.temp_dc = (int32_t)t_dk - 2731;
		pb_state.rem_mah = (int32_t)rem;
		pb_state.full_mah = full ? (int32_t)full : PB_DESIGN_MAH;
		pb_state.design_mah = des ? (int32_t)des : PB_DESIGN_MAH;
		pb_state.cycles = (int32_t)cyc;
		pb_state.health = hlth ? (int32_t)hlth : 100;
		pb_state.flags = flg;
		pb_state.external = ext;
		pb_state.charging = chg;
		pb_state.full = (pct >= 100 && fc);
		lck_mtx_unlock(&pb_lock);
	}
	return e;
}

bool pudding_battery_get(struct pudding_battery_info *out, size_t size);
bool
pudding_battery_get(struct pudding_battery_info *out, size_t size)
{
	if (!out || size != sizeof(*out)) {
		return false;
	}
	lck_mtx_lock(&pb_lock);
	bool ok = pb_state.valid;
	if (ok) {
		*out = pb_state;
	}
	lck_mtx_unlock(&pb_lock);
	return ok;
}

static void
pb_thread(void *arg, wait_result_t res)
{
	(void)arg;
	(void)res;
	pb_smmu_ensure_passthrough(0xb6u);
	pb_smmu_ensure_passthrough(0xa3u);
	uint32_t n = 0;
	int prev_ext = -1, prev_chg = -1;
	uint32_t chg_logs = 0;
	for (;;) {
		n++;
		int e = pb_poll_once(n == 1);
		struct pudding_battery_info s = {0};
		bool ok = pudding_battery_get(&s, sizeof(s));
		bool flipped = ok && (prev_ext != (s.external ? 1 : 0) || prev_chg != (s.charging ? 1 : 0));
		if (flipped) {
			prev_ext = s.external ? 1 : 0;
			prev_chg = s.charging ? 1 : 0;
		}
		if (e != 0 || n == 1 || (n % 60u) == 0 || (flipped && chg_logs < 32u)) {
			if (flipped) chg_logs++;
			pb_log("[PUBATT] n=%u err=%d ok=%d soc=%d%% v=%dmV i=%dmA t=%d.%dC rem=%d/%dmAh cyc=%d flg=0x%x ext=%d chg=%d\n",
			    n, e, ok ? 1 : 0, s.soc, s.voltage_mv, s.current_ma,
			    s.temp_dc / 10, (s.temp_dc < 0 ? -s.temp_dc : s.temp_dc) % 10,
			    s.rem_mah, s.full_mah, s.cycles, s.flags,
			    s.external ? 1 : 0, s.charging ? 1 : 0);
		}
		uint64_t deadline = 0;
		clock_interval_to_deadline(PB_PERIOD_MS, NSEC_PER_MSEC, &deadline);
		(void)assert_wait_deadline(&pb_chan, THREAD_UNINT, deadline);
		thread_block(THREAD_CONTINUE_NULL);
	}
}

void pudding_battery_init(void);
void
pudding_battery_init(void)
{
	uint32_t on = 1u;
	thread_t th;
	if (pb_started) {
		return;
	}
	pb_started = true;
	(void)PE_parse_boot_argn("pudding_gauge", &on, sizeof(on));
	if (!on) {
		pb_log("[PUBATT] disabled\n");
		return;
	}
	if (kernel_thread_start(pb_thread, NULL, &th) == KERN_SUCCESS) {
		thread_deallocate(th);
	} else {
		pb_log("[PUBATT] thread start failed\n");
	}
}
