/*
 * Qualcomm GPI DMA engine (polled, one GPII) for SM8850 GSI-only I2C serial engines.
 * Ported from data-a-live bsd/dev/pandora_gpi.c (patches 0240-0242) with self-contained
 * PoC cache ops and persistent-ring [PUGPI] logging.
 */
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/errno.h>
#include <kern/clock.h>
#include <machine/machine_routines.h>
#include <vm/pmap.h>
#include <vm/vm_kern.h>
#include <stdarg.h>
#include "pudding_gpi.h"

extern vm_offset_t ml_io_map(vm_offset_t, vm_size_t);
extern uint64_t kvtophys(vm_offset_t);
extern void pudding_fbcon_mark(const char *);

#define CH_CNTXT(n, k)      (0x20000u + 0x4000u * (n) + 0x80u * (k))
#define CH_QOS(n, k)        (0x2005cu + 0x4000u * (n) + 0x80u * (k))
#define CH_SCRATCH(n, k, i) (0x20060u + 0x4000u * (n) + 0x80u * (k) + 4u * (i))
#define EV_CNTXT(n)         (0x21000u + 0x4000u * (n))
#define CH_DB(n, k)         (0x22000u + 0x4000u * (n) + 0x8u * (k))
#define EV_DB(n)            (0x22100u + 0x4000u * (n))
#define CH_CMD(n)           (0x23008u + 0x4000u * (n))
#define EV_CMD(n)           (0x23010u + 0x4000u * (n))
#define TYPE_IRQ(n)         (0x23080u + 0x4000u * (n))
#define TYPE_IRQ_MSK(n)     (0x23088u + 0x4000u * (n))
#define SRC_CH_IRQ(n)       (0x23090u + 0x4000u * (n))
#define SRC_EV_IRQ(n)       (0x23094u + 0x4000u * (n))
#define SRC_CH_IRQ_MSK(n)   (0x23098u + 0x4000u * (n))
#define SRC_EV_IRQ_MSK(n)   (0x2309cu + 0x4000u * (n))
#define SRC_CH_IRQ_CLR(n)   (0x230a0u + 0x4000u * (n))
#define SRC_EV_IRQ_CLR(n)   (0x230a4u + 0x4000u * (n))
#define IEOB_IRQ_MSK(n)     (0x230b8u + 0x4000u * (n))
#define IEOB_IRQ_CLR(n)     (0x230c0u + 0x4000u * (n))
#define GLOB_IRQ_STTS(n)    (0x23100u + 0x4000u * (n))
#define GLOB_IRQ_EN(n)      (0x23108u + 0x4000u * (n))
#define GLOB_IRQ_CLR(n)     (0x23110u + 0x4000u * (n))
#define GPII_IRQ_STTS(n)    (0x23118u + 0x4000u * (n))
#define GPII_IRQ_EN(n)      (0x23120u + 0x4000u * (n))
#define GPII_IRQ_CLR(n)     (0x23128u + 0x4000u * (n))
#define INTSET(n)           (0x23180u + 0x4000u * (n))
#define MSI_LSB(n)          (0x23188u + 0x4000u * (n))
#define MSI_MSB(n)          (0x2318cu + 0x4000u * (n))
#define ERROR_LOG(n)        (0x23200u + 0x4000u * (n))
#define CNTXT_SCRATCH(n, i) (0x23400u + 0x4000u * (n) + 4u * (i))

#define CX_CONFIG     0x00u
#define CX_LENGTH     0x04u
#define CX_BASE_LSB   0x08u
#define CX_BASE_MSB   0x0cu
#define CX_RP_LSB     0x10u
#define CX_INT_MOD    0x20u
#define CX_MSI_LSB    0x28u
#define CX_MSI_MSB    0x2cu
#define CX_RPU_LSB    0x30u
#define CX_RPU_MSB    0x34u

#define OP_ALLOCATE   0u
#define OP_START      1u
#define OP_STOP       2u
#define OP_RESET      9u
#define OP_DEALLOC    10u
#define ST_NOT_ALLOC  0u
#define ST_ALLOCATED  1u
#define ST_STARTED    2u
#define ST_STOPPED    3u

#define RING_LEN      (64u * PGPI_EL_SIZE)
#define EV_LEN        (128u * PGPI_EL_SIZE)
#define TX_RING       0x0000u
#define RX_RING       0x0400u
#define EV_RING       0x0800u
#define TX_BUF        0x1000u
#define RX_BUF        0x1800u
#define BUF_MAX       0x800u
#define MEM_LEN       0x2000u

#define PROTO_GPI       2u
#define CMD_TIMEOUT_MS  250u
#define XFER_TIMEOUT_MS 100u

static uint32_t gpi_log_lines;

static void
gpi_log(const char *fmt, ...)
{
	if (gpi_log_lines >= 64u) {
		return;
	}
	gpi_log_lines++;
	char buf[224];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	if (n > 0) {
		pudding_fbcon_mark(buf);
	}
}

static void
gpi_dcache_clean(vm_offset_t va, size_t len)
{
	uintptr_t p = (uintptr_t)va & ~(uintptr_t)63u;
	uintptr_t end = (uintptr_t)va + len;
	for (; p < end; p += 64u) {
		__asm__ volatile("dc cvac, %0" :: "r"(p) : "memory");
	}
	__asm__ volatile("dsb sy" ::: "memory");
}

static void
gpi_dcache_flush(vm_offset_t va, size_t len)
{
	uintptr_t p = (uintptr_t)va & ~(uintptr_t)63u;
	uintptr_t end = (uintptr_t)va + len;
	for (; p < end; p += 64u) {
		__asm__ volatile("dc civac, %0" :: "r"(p) : "memory");
	}
	__asm__ volatile("dsb sy" ::: "memory");
}

static void
gpi_udelay(uint32_t us)
{
	uint64_t ticks = 0;
	nanoseconds_to_absolutetime((uint64_t)us * 1000ULL, &ticks);
	uint64_t deadline = mach_absolute_time() + ticks;
	while (mach_absolute_time() < deadline) {
		__asm__ volatile("yield" ::: "memory");
	}
}

static uint32_t
rd(const PuddingGpi *g, uint32_t off)
{
	uint32_t v = *(volatile uint32_t *)(g->regs + off - g->ee_offset);
	__asm__ volatile("dmb oshld" ::: "memory");
	return v;
}

static void
wr(const PuddingGpi *g, uint32_t off, uint32_t v)
{
	__asm__ volatile("dmb oshst" ::: "memory");
	*(volatile uint32_t *)(g->regs + off - g->ee_offset) = v;
	__asm__ volatile("dsb osh" ::: "memory");
}

static int
command(PuddingGpi *g, bool ev, uint32_t op, uint32_t chid, uint32_t state)
{
	const uint32_t n = g->gpii, cx = ev ? EV_CNTXT(n) : CH_CNTXT(n, chid);
	wr(g, ev ? EV_CMD(n) : CH_CMD(n), (op << 24) | (ev ? 0u : chid));
	uint32_t now = 0;
	for (unsigned t = 0; t < CMD_TIMEOUT_MS * 10u; t++) {
		now = (rd(g, cx + CX_CONFIG) >> 20) & 0xfu;
		if (now == state) {
			break;
		}
		gpi_udelay(100);
	}
	wr(g, ev ? SRC_EV_IRQ_CLR(n) : SRC_CH_IRQ_CLR(n), ev ? 1u : (1u << chid));
	if (now != state) {
		gpi_log("[PUGPI] gpii %u %s %u op %u: st=%u want=%u irq=0x%x log=0x%x\n",
		    n, ev ? "ev" : "ch", chid, op, now, state, rd(g, TYPE_IRQ(n)), rd(g, ERROR_LOG(n)));
		return ETIMEDOUT;
	}
	return 0;
}

static void
put_tre(PuddingGpi *g, bool rx, const PgpiTre *t)
{
	uint32_t *wp = rx ? &g->rx_wp : &g->tx_wp;
	memcpy((void *)(g->mem + (rx ? RX_RING : TX_RING) + *wp), t, sizeof(*t));
	*wp = (*wp + PGPI_EL_SIZE) % RING_LEN;
}

static void
doorbell(PuddingGpi *g, bool rx)
{
	const uint32_t base = rx ? RX_RING : TX_RING, wp = rx ? g->rx_wp : g->tx_wp;
	gpi_dcache_clean(g->mem + base, RING_LEN);
	wr(g, CH_DB(g->gpii, rx ? 1u : 0u), (uint32_t)(g->mem_pa + base + wp));
}

static int
wait_done(PuddingGpi *g, uint32_t chid, uint32_t *len)
{
	const uint32_t n = g->gpii;
	for (unsigned t = 0; t < XFER_TIMEOUT_MS * 10u; t++) {
		const uint32_t hw = (uint32_t)(rd(g, EV_CNTXT(n) + CX_RP_LSB) - (uint32_t)(g->mem_pa + EV_RING));
		if (hw == g->ev_rp) {
			gpi_udelay(100);
			continue;
		}
		gpi_dcache_flush(g->mem + EV_RING, EV_LEN);
		int result = -1;
		while (g->ev_rp != hw) {
			const PgpiEvent e = pgpi_event((const uint32_t *)(g->mem + EV_RING + g->ev_rp));
			if (e.type != PGPI_EV_XFER_DONE || e.code == PGPI_CODE_ERROR) {
				gpi_log("[PUGPI] ev type=0x%x ch=%u code=%u st=0x%x len=%u\n",
				    e.type, e.chid, e.code, e.status, e.length);
			}
			if (e.type == PGPI_EV_XFER_DONE && e.chid == chid && result < 0) {
				result = (e.code == PGPI_CODE_ERROR) ? EIO : 0;
				*len = e.length;
			}
			g->ev_rp = (g->ev_rp + PGPI_EL_SIZE) % EV_LEN;
			g->ev_wp = (g->ev_wp + PGPI_EL_SIZE) % EV_LEN;
		}
		wr(g, EV_DB(n), (uint32_t)(g->mem_pa + EV_RING + g->ev_wp));
		wr(g, IEOB_IRQ_CLR(n), 1);
		if (result >= 0) {
			return result;
		}
	}
	gpi_log("[PUGPI] gpii %u ch %u timeout (irq=0x%x log=0x%x tx=%u rx=%u)\n",
	    n, chid, rd(g, TYPE_IRQ(n)), rd(g, ERROR_LOG(n)),
	    (rd(g, CH_CNTXT(n, 0)) >> 20) & 0xfu, (rd(g, CH_CNTXT(n, 1)) >> 20) & 0xfu);
	return ETIMEDOUT;
}

int
pudding_gpi_open(PuddingGpi *g, uint64_t block_pa, uint32_t block_len, uint32_t ee_offset,
    uint32_t gpii, uint32_t seid, uint32_t proto)
{
	const vm_offset_t regs = g->regs, mem = g->mem;
	const uint64_t mem_pa = g->mem_pa;
	const bool quiet = g->quiet;
	bzero(g, sizeof(*g));
	g->ee_offset = ee_offset;
	g->gpii = gpii;
	g->seid = seid;
	g->proto = proto;
	g->quiet = quiet;
	g->regs = regs ? regs : ml_io_map((vm_offset_t)block_pa, block_len);
	if (!g->regs) {
		return ENOMEM;
	}
	g->mem = mem;
	g->mem_pa = mem_pa;
	const uint32_t n = gpii;
	if ((((rd(g, CH_CNTXT(n, 0)) | rd(g, CH_CNTXT(n, 1)) | rd(g, EV_CNTXT(n))) >> 20) & 0xfu) != 0) {
		return EBUSY;
	}
	g->owned = true;
	if (!g->mem) {
		if (kmem_alloc_contig(kernel_map, &g->mem, MEM_LEN, 0xfff, 0, 0, KMA_NONE,
		    VM_KERN_MEMORY_BSD) != KERN_SUCCESS || !g->mem) {
			g->mem = 0;
			return ENOMEM;
		}
		g->mem_pa = kvtophys(g->mem);
		if (!g->mem_pa || g->mem_pa >= (1ULL << 36)) {
			gpi_log("[PUGPI] bad mem_pa=0x%llx\n", (unsigned long long)g->mem_pa);
			return ENOMEM;
		}
	}
	bzero((void *)g->mem, MEM_LEN);
	gpi_dcache_clean(g->mem, MEM_LEN);

	wr(g, TYPE_IRQ_MSK(n), 0x4fu);
	wr(g, IEOB_IRQ_MSK(n), 1);
	wr(g, SRC_CH_IRQ_MSK(n), 3);
	wr(g, SRC_EV_IRQ_MSK(n), 1);
	wr(g, GLOB_IRQ_EN(n), 0xf);
	wr(g, GPII_IRQ_EN(n), 0xf);
	wr(g, MSI_LSB(n), 0);
	wr(g, MSI_MSB(n), 0);
	wr(g, CNTXT_SCRATCH(n, 0), 0);
	wr(g, CNTXT_SCRATCH(n, 1), 0);
	wr(g, INTSET(n), 1);
	wr(g, ERROR_LOG(n), 0);

	int e = command(g, true, OP_ALLOCATE, 0, ST_ALLOCATED);
	if (e) {
		return e;
	}
	const uint64_t ev = g->mem_pa + EV_RING;
	wr(g, EV_CNTXT(n) + CX_CONFIG, (PGPI_EL_SIZE << 24) | (1u << 16) | 2u);
	wr(g, EV_CNTXT(n) + CX_LENGTH, EV_LEN);
	wr(g, EV_CNTXT(n) + CX_BASE_LSB, (uint32_t)ev);
	wr(g, EV_CNTXT(n) + CX_BASE_MSB, (uint32_t)(ev >> 32));
	wr(g, EV_DB(n) + 4, (uint32_t)(ev >> 32));
	wr(g, EV_CNTXT(n) + CX_INT_MOD, 0);
	wr(g, EV_CNTXT(n) + CX_MSI_LSB, 0);
	wr(g, EV_CNTXT(n) + CX_MSI_MSB, 0);
	wr(g, EV_CNTXT(n) + CX_RPU_LSB, 0);
	wr(g, EV_CNTXT(n) + CX_RPU_MSB, 0);
	g->ev_wp = EV_LEN - PGPI_EL_SIZE;
	wr(g, EV_DB(n), (uint32_t)(ev + g->ev_wp));

	for (uint32_t k = 0; k < 2 && !e; k++) {
		const uint64_t ring = g->mem_pa + (k ? RX_RING : TX_RING);
		e = command(g, false, OP_ALLOCATE, k, ST_ALLOCATED);
		if (e) {
			break;
		}
		wr(g, CH_CNTXT(n, k) + CX_CONFIG, (PGPI_EL_SIZE << 24) | ((k ? 0u : 1u) << 3) | PROTO_GPI);
		wr(g, CH_CNTXT(n, k) + CX_LENGTH, RING_LEN);
		wr(g, CH_CNTXT(n, k) + CX_BASE_LSB, (uint32_t)ring);
		wr(g, CH_CNTXT(n, k) + CX_BASE_MSB, (uint32_t)(ring >> 32));
		wr(g, CH_DB(n, k) + 4, (uint32_t)(ring >> 32));
		wr(g, CH_SCRATCH(n, k, 0), ((1u - k) << 16) | ((proto & 0xfu) << 4) | (seid & 7u));
		wr(g, CH_SCRATCH(n, k, 1), 0);
		wr(g, CH_SCRATCH(n, k, 2), 0);
		wr(g, CH_SCRATCH(n, k, 3), 0);
		wr(g, CH_QOS(n, k), 1);
	}
	for (uint32_t k = 0; k < 2 && !e; k++) {
		e = command(g, false, OP_START, k, ST_STARTED);
	}
	if (!quiet || e) {
		gpi_log("[PUGPI] open gpii=%u se=%u pa=0x%llx err=%d\n",
		    n, seid, (unsigned long long)g->mem_pa, e);
	}
	g->open = (e == 0);
	return e;
}

int
pudding_gpi_i2c(PuddingGpi *g, const PgpiI2cClock *clk, uint8_t addr, const uint8_t *w,
    unsigned nw, uint8_t *r, unsigned nr)
{
	if (!g->open || nw > BUF_MAX || nr > BUF_MAX || (!nw && !nr)) {
		return EINVAL;
	}
	uint32_t len = 0;
	int e = 0;
	bool config = true;
	if (nw) {
		PgpiTre t = pgpi_i2c_config0(clk);
		put_tre(g, false, &t);
		t = pgpi_i2c_go(PGPI_I2C_WRITE, addr, nr != 0, 0, 0);
		put_tre(g, false, &t);
		if (nw <= 8) {
			t = pgpi_imm(w, nw);
		} else {
			memcpy((void *)(g->mem + TX_BUF), w, nw);
			gpi_dcache_clean(g->mem + TX_BUF, BUF_MAX);
			t = pgpi_dma(g->mem_pa + TX_BUF, nw);
		}
		put_tre(g, false, &t);
		doorbell(g, false);
		e = wait_done(g, 0, &len);
		config = false;
	}
	if (!e && nr) {
		gpi_dcache_flush(g->mem + RX_BUF, BUF_MAX);
		PgpiTre t = pgpi_dma(g->mem_pa + RX_BUF, nr);
		put_tre(g, true, &t);
		if (config) {
			t = pgpi_i2c_config0(clk);
			put_tre(g, false, &t);
		}
		t = pgpi_i2c_go(PGPI_I2C_READ, addr, 0, nr, 1);
		put_tre(g, false, &t);
		doorbell(g, true);
		doorbell(g, false);
		e = wait_done(g, 1, &len);
		gpi_dcache_flush(g->mem + RX_BUF, BUF_MAX);
		memcpy(r, (const void *)(g->mem + RX_BUF), nr);
	}
	return e;
}

void
pudding_gpi_close(PuddingGpi *g)
{
	if (!g->regs || !g->owned) {
		return;
	}
	const uint32_t n = g->gpii;
	if (g->open) {
		for (uint32_t k = 0; k < 2; k++) {
			(void)command(g, false, OP_STOP, k, ST_STOPPED);
			(void)command(g, false, OP_RESET, k, ST_ALLOCATED);
		}
	}
	for (uint32_t k = 0; k < 2; k++) {
		wr(g, CH_CMD(n), (OP_DEALLOC << 24) | k);
		gpi_udelay(1000);
		wr(g, SRC_CH_IRQ_CLR(n), 1u << k);
	}
	(void)command(g, true, OP_RESET, 0, ST_ALLOCATED);
	wr(g, EV_CMD(n), OP_DEALLOC << 24);
	gpi_udelay(1000);
	wr(g, SRC_EV_IRQ_CLR(n), 1);
	wr(g, TYPE_IRQ_MSK(n), 0);
	wr(g, IEOB_IRQ_MSK(n), 0);
	wr(g, SRC_CH_IRQ_MSK(n), 0);
	wr(g, SRC_EV_IRQ_MSK(n), 0);
	wr(g, GLOB_IRQ_EN(n), 0);
	wr(g, GPII_IRQ_EN(n), 0);
	wr(g, INTSET(n), 0);
	g->open = g->owned = false;
}
