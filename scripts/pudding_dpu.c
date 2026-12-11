/*
 * Pudding (Xiaomi 17, SM8850 / Kaanapali, DPU v13.0) display probe & zero-copy hardware scanout.
 *
 * Ported from data-a-live patches 0215 + 0217 and generalized for Xiaomi 17's live.dts
 * (qcom,mdss_mdp@9800000, qcom,sde-hw-version=0xd0000000, apps-smmu@15000000,
 * qcom,handoff-smrs=<0x800 0x02>, qcom,actlr=<0x800 0x02 0x01>, 1220x2656 120Hz panel):
 *   - Dynamically discovers the active CTL (CTL0..5) and active SSPP pipe(s) reading the ABL
 *     framebuffer (supports VIG0+VIG1, DMA0+DMA1, or single-pipe layouts, with or without
 *     baked horizontal SRC0_ADDR offsets).
 *   - Identity-maps all ABL panel memory in the display's own apps_smmu bank (e.g. bank 2)
 *     using ArmSmmu4K native 4K stage-1 tables, verifies 100 ms with zero faults and live
 *     INTF frame/line progression (supporting both Video Mode and Command Mode), and rolls
 *     back cleanly to ABL's translation-off state on any fault or stall.
 *   - Maps IOSurface physical pages into 16 MiB 32-bit IOVA slots [0x80000000..0x90000000),
 *     flips SRC0_ADDR + YSTRIDE0 + CTL_FLUSH on VSYNC, and verifies SC_CURRENT0 latch with
 *     automatic rollback to CPU copy on any unexpected hardware fault or initial latch timeout.
 *   - Opt-out boot-args: pudding_dpu_probe=0, pudding_scanout=0.
 */
#include <sys/param.h>
#include <sys/systm.h>
#include <sys/errno.h>
#include <stdarg.h>
#include <kern/clock.h>
#include <pexpert/pexpert.h>
#include <machine/machine_routines.h>
#include <vm/vm_kern.h>
#include <vm/pmap.h>
#include <arm/caches_internal.h>
#include "ArmSmmu4K.h"
#include "ArmSmmu4KContext.h"
#include "ArmSmmu4KProgram.h"
#include "ArmSmmu4KMmio.h"

extern vm_offset_t ml_io_map_unmappable(vm_offset_t, vm_size_t, unsigned int);
extern ppnum_t pmap_find_phys(pmap_t pmap, addr64_t va);
extern void IOSleep(unsigned int milliseconds);
extern void pudding_fbcon_mark(const char *);
extern void pudding_log_pump(void);

#define dpu_map(pa, len)  ml_io_map_unmappable((vm_offset_t)(pa), (vm_size_t)(len), VM_WIMG_IO)

#define DPU_MDSS_PA       0x09800000u
#define DPU_MDSS_LEN      0x001c8800u
#define DPU_MDP           0x1000u
#define DPU_CTL(n)        (DPU_MDP + 0x1f000u + 0x1000u * (n))
#define DPU_LM(n)         (DPU_MDP + 0x103000u + 0x8000u * (n))
#define DPU_INTF(n)       (DPU_MDP + 0x18d000u + 0x1000u * (n))
#define DPU_TEARI(n)      (DPU_MDP + 0x18d800u + 0x1000u * (n))
#define DPU_REC0          0x1000u
#define DPU_REC1          0x3000u
#define DPU_SMMU_PA       0x15000000u
#define DPU_SID           0x800u

#define SC_SMMU_BYTES     0x100000u
#define SC_SMR_VALID      (1u << 31)
/* CB_FSR fault bits (TF..UUT, SS, MULTI); ignore bits 10:9 FORMAT (0x400 at boot). */
#define SC_FSR_FAULT      (0x1feu | (1u << 30) | (1u << 31))
#define SC_ACTLR          0x1u               /* live.dts qcom,actlr <0x800 0x02 0x01> */
#define SC_TABLE_PAGES    256u               /* 1 MiB contiguous table pool */
#define SC_SLOT_BASE      0x80000000u
#define SC_SLOT_BYTES     (16u << 20)
#define SC_SLOTS          16u
#define SC_MAX_PIPES      4u

/* DPU v13 SSPP REC0/REC1 register offsets */
#define SC_OP_MODE        0x08u
#define SC_SRC_SIZE       0x14u
#define SC_SRC_XY         0x18u
#define SC_OUT_SIZE       0x1cu
#define SC_OUT_XY         0x20u
#define SC_SRC0_ADDR      0x4cu
#define SC_YSTRIDE0       0x5cu
#define SC_CURRENT0       0x64u
#define SC_ACTIVE         0xc8u
#define SC_PIPE_FLUSH     0xd4u

static const struct {
	const char *name;
	uint32_t base;
	uint8_t flush_bit;
	uint8_t fetch_bit;
} dpu_sspp[] = {
	{ "vig0", 0x2b000u,  0u, 16u },
	{ "vig1", 0x34000u,  1u, 17u },
	{ "vig2", 0x3d000u,  2u, 18u },
	{ "vig3", 0x46000u, 18u, 19u },
	{ "dma0", 0x97000u, 11u,  0u },
	{ "dma1", 0xa0000u, 12u,  1u },
	{ "dma2", 0xa9000u, 24u,  2u },
	{ "dma3", 0xb2000u, 25u,  3u },
	{ "dma4", 0xbb000u, 13u,  4u },
	{ "dma5", 0xc4000u, 14u,  5u },
};

static vm_offset_t dpu_va;

static void
dpu_log(const char *fmt, ...)
{
	char buf[280];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	if (n > 0) {
		pudding_fbcon_mark(buf);
	}
}

static inline uint32_t
dpu_rd(uint32_t off)
{
	return *(volatile uint32_t *)(dpu_va + off);
}

static inline void
dpu_wr(uint32_t off, uint32_t v)
{
	*(volatile uint32_t *)(dpu_va + off) = v;
}

static inline uint32_t
io_rd(vm_offset_t va, uint32_t off)
{
	return *(volatile uint32_t *)(va + off);
}

static uint64_t
phys_rd64(uint64_t pa)
{
	vm_offset_t va = dpu_map(pa & ~0xfffull, 0x1000u);
	if (!va) {
		return 0;
	}
	return *(volatile uint64_t *)(va + (pa & 0xff8u));
}

static uint64_t
dpu_walk(uint64_t ttbr, uint32_t tcr, uint64_t iova, uint64_t *tables, unsigned *levels)
{
	const unsigned t0sz = tcr & 0x3fu, bits = 64u - t0sz;
	unsigned level = bits > 39u ? 0u : bits > 30u ? 1u : 2u;
	uint64_t table = ttbr & 0x0000fffffffff000ull;
	*levels = 0;
	if (((tcr >> 14) & 3u) != 0u) {
		return ~0ull;
	}
	for (; level <= 3u; level++) {
		const unsigned shift = 12u + 9u * (3u - level);
		const uint64_t d = phys_rd64(table + 8u * ((iova >> shift) & 0x1ffu));
		tables[(*levels)++] = table;
		if ((d & 1u) == 0u) {
			return ~0ull;
		}
		if (level < 3u && (d & 2u) == 0u) {
			return (d & 0x0000fffffffff000ull & ~((1ull << shift) - 1ull)) | (iova & ((1ull << shift) - 1ull));
		}
		if (level == 3u) {
			return (d & 0x0000fffffffff000ull) | (iova & 0xfffu);
		}
		table = d & 0x0000fffffffff000ull;
	}
	return ~0ull;
}

static void
dpu_smmu_dump(uint64_t fetch, uint64_t fb)
{
	vm_offset_t gr0 = dpu_map(DPU_SMMU_PA, 0x1000u);
	if (!gr0) {
		dpu_log("[PUDPU] apps SMMU not mapped\n");
		return;
	}
	const uint32_t id0 = io_rd(gr0, 0x20u), id1 = io_rd(gr0, 0x24u), nsmr = id0 & 0xffu;
	const uint64_t page = (id1 & (1u << 31)) ? 0x10000ull : 0x1000ull;
	const uint64_t numpage = 1ull << (((id1 >> 28) & 7u) + 1u);
	bool any = false;
	for (unsigned i = 0; i < nsmr; i++) {
		const uint32_t smr = io_rd(gr0, 0x800u + 4u * i);
		if (!(smr & SC_SMR_VALID) || ((DPU_SID ^ smr) & ~(smr >> 16) & 0x7fffu) != 0u) {
			continue;
		}
		any = true;
		const uint32_t s2cr = io_rd(gr0, 0xc00u + 4u * i);
		const uint32_t type = (s2cr >> 16) & 3u, cb = s2cr & 0xffu;
		dpu_log("[PUDPU] SMMU SMR %u %08x (id 0x%x mask 0x%x) S2CR %08x (%s bank %u)\n",
		    i, smr, smr & 0x7fffu, (smr >> 16) & 0x7fffu, s2cr,
		    type == 0u ? "translate" : type == 1u ? "bypass" : "fault", cb);
		if (type != 0u) {
			continue;
		}
		vm_offset_t gr1 = dpu_map(DPU_SMMU_PA + page, 0x1000u);
		vm_offset_t cbv = dpu_map(DPU_SMMU_PA + numpage * page + cb * page, 0x1000u);
		if (!gr1 || !cbv) {
			dpu_log("[PUDPU] SMMU bank %u not mapped\n", cb);
			continue;
		}
		const uint32_t cbar = io_rd(gr1, 4u * cb), cba2r = io_rd(gr1, 0x800u + 4u * cb);
		const uint32_t sctlr = io_rd(cbv, 0x0u), tcr = io_rd(cbv, 0x30u);
		const uint64_t ttbr0 = io_rd(cbv, 0x20u) | ((uint64_t)io_rd(cbv, 0x24u) << 32);
		dpu_log("[PUDPU] SMMU bank %u: cbar %08x cba2r %08x sctlr %08x actlr %08x tcr %08x ttbr0 0x%llx fsr %08x\n",
		    cb, cbar, cba2r, sctlr, io_rd(cbv, 0x4u), tcr, (unsigned long long)ttbr0, io_rd(cbv, 0x58u));
		if ((sctlr & 1u) && fetch) {
			uint64_t tables[4] = { 0, 0, 0, 0 };
			unsigned levels = 0;
			const uint64_t pa = dpu_walk(ttbr0, tcr, fetch, tables, &levels);
			dpu_log("[PUDPU] SMMU walk 0x%llx -> 0x%llx (fb 0x%llx)\n",
			    (unsigned long long)fetch, (unsigned long long)pa, (unsigned long long)fb);
		}
	}
	if (!any) {
		dpu_log("[PUDPU] no SMMU stream match for 0x%x (of %u)\n", DPU_SID, nsmr);
	}
}

static void
dpu_sample(const char *when, uint32_t pipes)
{
	dpu_log("[PUDPU] %s: intf1 frame %u line %u tear %u st %08x intr %08x | ctl0 flush %08x ctl1 flush %08x\n",
	    when, dpu_rd(DPU_INTF(1) + 0xacu), dpu_rd(DPU_INTF(1) + 0xb0u), dpu_rd(DPU_INTF(1) + 0x2b0u),
	    dpu_rd(DPU_INTF(1) + 0x26cu), dpu_rd(DPU_INTF(1) + 0x1c4u),
	    dpu_rd(DPU_CTL(0) + 0x18u), dpu_rd(DPU_CTL(1) + 0x18u));
	for (unsigned p = 0; p < sizeof(dpu_sspp) / sizeof(dpu_sspp[0]); p++) {
		if (pipes & (1u << p)) {
			const uint32_t b = DPU_MDP + dpu_sspp[p].base;
			dpu_log("[PUDPU] %s: %s cur %08x/%08x act %08x fl %08x\n",
			    when, dpu_sspp[p].name, dpu_rd(b + DPU_REC0 + SC_CURRENT0),
			    dpu_rd(b + DPU_REC1 + SC_CURRENT0), dpu_rd(b + DPU_REC0 + SC_ACTIVE),
			    dpu_rd(b + DPU_REC0 + SC_PIPE_FLUSH));
		}
	}
}

void pudding_dpu_probe(uint64_t fb);
void
pudding_dpu_probe(uint64_t fb)
{
	static bool probed = false;
	if (probed) {
		return;
	}
	probed = true;
	int on = 1;
	(void)PE_parse_boot_argn("pudding_dpu_probe", &on, sizeof(on));
	if (!on) {
		return;
	}
	if (!dpu_va) {
		dpu_va = dpu_map(DPU_MDSS_PA, DPU_MDSS_LEN);
	}
	if (!dpu_va) {
		dpu_log("[PUDPU] MDSS not mapped\n");
		return;
	}
	dpu_log("[PUDPU] MDSS hw %08x DPU top %08x %08x %08x %08x\n",
	    dpu_rd(0u), dpu_rd(DPU_MDP), dpu_rd(DPU_MDP + 4u), dpu_rd(DPU_MDP + 8u), dpu_rd(DPU_MDP + 0xcu));

	for (unsigned n = 0; n < 6u; n++) {
		const uint32_t c = DPU_CTL(n);
		const uint32_t intf = dpu_rd(c + 0xf4u), fetch = dpu_rd(c + 0xfcu), pipe = dpu_rd(c + 0x12cu);
		if (intf == 0u && fetch == 0u && pipe == 0u) {
			continue;
		}
		dpu_log("[PUDPU] ctl%u: top %08x fl %08x intf %08x fetch %08x pipe %08x layer %08x dsc %08x\n",
		    n, dpu_rd(c + 0x14u), dpu_rd(c + 0x18u), intf, fetch, pipe, dpu_rd(c + 0x130u), dpu_rd(c + 0xe8u));
	}

	uint32_t pipes = 0;
	uint64_t fetch = 0;
	for (unsigned p = 0; p < sizeof(dpu_sspp) / sizeof(dpu_sspp[0]); p++) {
		const uint32_t b = DPU_MDP + dpu_sspp[p].base;
		for (unsigned r = 0; r < 2u; r++) {
			const uint32_t q = b + (r ? DPU_REC1 : DPU_REC0);
			const uint32_t size = dpu_rd(q + SC_SRC_SIZE);
			const uint32_t addr = dpu_rd(q + SC_SRC0_ADDR);
			const uint32_t cur = dpu_rd(q + SC_CURRENT0);
			if (size == 0u && addr == 0u && cur == 0u) {
				continue;
			}
			pipes |= 1u << p;
			if (!fetch && (cur || addr)) {
				fetch = cur ? cur : addr;
			}
			dpu_log("[PUDPU] %s r%u: fmt %08x unp %08x op %08x src %08x xy %08x out %08x oxy %08x addr %08x str %08x cur %08x\n",
			    dpu_sspp[p].name, r, dpu_rd(q + 0x0u), dpu_rd(q + 0x4u), dpu_rd(q + SC_OP_MODE),
			    size, dpu_rd(q + SC_SRC_XY), dpu_rd(q + SC_OUT_SIZE), dpu_rd(q + SC_OUT_XY),
			    addr, dpu_rd(q + SC_YSTRIDE0), cur);
		}
	}

	for (unsigned n = 1u; n <= 2u; n++) {
		const uint32_t i = DPU_INTF(n);
		const uint32_t eng = dpu_rd(i + 0x0u), cfg = dpu_rd(i + 0x4u);
		if (eng == 0u && cfg == 0u && n > 1u) {
			continue;
		}
		dpu_log("[PUDPU] intf%u: eng %08x cfg %08x cfg2 %08x fmt %08x trig %08x mux %08x st %08x cnt %08x auto %08x\n",
		    n, eng, cfg, dpu_rd(i + 0x60u), dpu_rd(i + 0x90u), dpu_rd(i + 0x84u),
		    dpu_rd(i + 0x25cu), dpu_rd(i + 0x26cu), dpu_rd(i + 0xa8u), dpu_rd(i + 0x2b4u));
	}

	dpu_sample("t0", pipes);
	IOSleep(100);
	dpu_sample("t0+100ms", pipes);
	dpu_smmu_dump(fetch, fb);
	pudding_log_pump();
}

/* ---------------- Zero-Copy Hardware Scanout ---------------- */

struct sc_pipe {
	const char *name;
	uint32_t rec;
	uint32_t orig_addr;
	uint32_t addr_off;
	uint32_t orig_stride;
	uint8_t flush_bit;
};

static struct {
	bool ready;
	bool on_panel;
	vm_offset_t smmu;
	ArmSmmu4KMmio mmio;
	ArmSmmu4KIo io;
	ArmSmmu4KConfig tcfg;
	ArmSmmu4KResult tables;
	ArmSmmu4KContextConfig ctx;
	vm_offset_t tva;
	uint64_t tpa;
	unsigned tnext, bank, smr;
	uint32_t panel_s2cr, cb_off;
	uint32_t ctl, intf, flush_mask;
	unsigned npipes;
	struct sc_pipe pipes[SC_MAX_PIPES];
	bool slot_used[SC_SLOTS];
	uint32_t last_latch_line;
	uint64_t shows, faults, timeouts;
} sc;

static inline uint32_t
sc_rd(uint32_t off)
{
	return *(volatile uint32_t *)(sc.smmu + off);
}

static inline void
sc_wr(uint32_t off, uint32_t v)
{
	*(volatile uint32_t *)(sc.smmu + off) = v;
	__asm__ volatile ("dsb sy" ::: "memory");
}

static bool
sc_map(uint64_t iova, const uint64_t *pages, uint32_t npages)
{
	const uint64_t pool = sc.tables.root_physical;
	const uint64_t out_limit = 1ull << sc.tcfg.output_bits;
	/* L3 valid page, AttrIndx=0 (MAIR0 0x44 NC), AP=RO (EL0+EL1), SH=OS(2), AF=1, nG=1, UXN+PXN */
	const uint64_t attr = (1u << 11) | (1u << 10) | (2u << 8) | (1u << 7) | (1u << 6) | 3u | (3ull << 53);
	const unsigned in = sc.tcfg.input_bits, start = sc.tables.start_level;

	for (uint32_t i = 0; i < npages; i++) {
		const uint64_t va = iova + 0x1000ull * i;
		const uint64_t page = pages[i];
		if ((page & 0xfffu) != 0u || page >= out_limit) {
			dpu_log("[PUDPU] map bad pa 0x%llx (oas %u)\n", (unsigned long long)page, sc.tcfg.output_bits);
			return false;
		}
		uint64_t *t = (uint64_t *)sc.tva;
		for (unsigned level = start; level < 3u; level++) {
			const unsigned shift = 39u - 9u * level;
			const unsigned width = level == start ? in - shift : 9u;
			uint64_t *e = &t[(va >> shift) & ((1u << width) - 1u)];
			if (!*e) {
				if (sc.tnext >= SC_TABLE_PAGES) {
					dpu_log("[PUDPU] table pool full at iova 0x%llx\n", (unsigned long long)va);
					return false;
				}
				*e = (pool + 0x1000ull * sc.tnext++) | 3u;
				clean_dcache64((addr64_t)(pool + ((vm_offset_t)e - sc.tva)), 8u, TRUE);
			}
			t = (uint64_t *)(sc.tva + ((*e & 0xfffffffff000ull) - pool));
		}
		uint64_t *leaf = &t[(va >> 12) & 511u];
		*leaf = (page & 0xfffffffff000ull) | attr;
		clean_dcache64((addr64_t)(pool + ((vm_offset_t)leaf - sc.tva)), 8u, TRUE);
	}
	__asm__ volatile ("dsb sy" ::: "memory");
	ArmSmmu4KProgramResult r;
	return ArmSmmu4KInvalidateAllOwnedContext(&sc.io, sc.bank, &sc.ctx, 1000u, &r) == ArmSmmu4KSuccess;
}

static void
sc_unmap(uint64_t iova, uint32_t npages)
{
	const uint64_t pool = sc.tables.root_physical;
	const unsigned in = sc.tcfg.input_bits, start = sc.tables.start_level;
	for (uint32_t i = 0; i < npages; i++) {
		const uint64_t va = iova + 0x1000ull * i;
		uint64_t *t = (uint64_t *)sc.tva;
		for (unsigned level = start; level < 3u && t; level++) {
			const unsigned shift = 39u - 9u * level;
			const unsigned width = level == start ? in - shift : 9u;
			const uint64_t e = t[(va >> shift) & ((1u << width) - 1u)];
			t = e ? (uint64_t *)(sc.tva + ((e & 0xfffffffff000ull) - pool)) : NULL;
		}
		if (t) {
			t[(va >> 12) & 511u] = 0;
			clean_dcache64((addr64_t)(pool + ((vm_offset_t)&t[(va >> 12) & 511u] - sc.tva)), 8u, TRUE);
		}
	}
	__asm__ volatile ("dsb sy" ::: "memory");
	ArmSmmu4KProgramResult r;
	(void)ArmSmmu4KInvalidateAllOwnedContext(&sc.io, sc.bank, &sc.ctx, 1000u, &r);
}

static bool
sc_flush_idle(void)
{
	for (unsigned i = 0; i < 250u; i++) {
		if ((dpu_rd(DPU_CTL(sc.ctl) + 0x18u) & sc.flush_mask) == 0u) {
			return true;
		}
		delay(100);
	}
	return false;
}

static void
sc_restore_panel_pipes(void)
{
	for (unsigned p = 0; p < sc.npipes; p++) {
		dpu_wr(sc.pipes[p].rec + SC_SRC0_ADDR, sc.pipes[p].orig_addr);
		dpu_wr(sc.pipes[p].rec + SC_YSTRIDE0, sc.pipes[p].orig_stride);
	}
	__asm__ volatile ("dsb sy" ::: "memory");
	dpu_wr(DPU_CTL(sc.ctl) + 0x18u, sc.flush_mask);
	sc.on_panel = true;
}

int pudding_scanout_init(uint64_t fb_pa, uint64_t fb_bytes, uint32_t w, uint32_t h);
int
pudding_scanout_init(uint64_t fb_pa, uint64_t fb_bytes, uint32_t w, uint32_t h)
{
	if (sc.ready) {
		return 0;
	}
	int on = 1;
	(void)PE_parse_boot_argn("pudding_scanout", &on, sizeof(on));
	if (!on) {
		dpu_log("[PUDPU] scanout off (pudding_scanout=0): CPU copy\n");
		return ENOTSUP;
	}
	if (!dpu_va) {
		dpu_va = dpu_map(DPU_MDSS_PA, DPU_MDSS_LEN);
	}
	if (!sc.smmu) {
		sc.smmu = dpu_map(DPU_SMMU_PA, SC_SMMU_BYTES);
	}
	if (!dpu_va || !sc.smmu) {
		dpu_log("[PUDPU] scanout map failed: CPU copy\n");
		return ENOMEM;
	}

	/* 1. Dynamically discover the active CTL driving INTF1/DSI0 (or first active CTL). */
	uint32_t found_ctl = ~0u, found_intf = 1u;
	for (unsigned n = 0; n < 6u; n++) {
		const uint32_t c = DPU_CTL(n);
		const uint32_t intf = dpu_rd(c + 0xf4u);
		const uint32_t fetch = dpu_rd(c + 0xfcu);
		if ((intf & (1u << 1)) && fetch != 0u) {
			found_ctl = n;
			found_intf = 1u;
			break;
		}
		if (found_ctl == ~0u && intf != 0u && fetch != 0u) {
			found_ctl = n;
			found_intf = (intf & (1u << 2)) ? 2u : 1u;
		}
	}
	if (found_ctl == ~0u) {
		dpu_log("[PUDPU] scanout: no active CTL found: CPU copy\n");
		return ENODEV;
	}
	sc.ctl = found_ctl;
	sc.intf = found_intf;

	/* 2. Discover active SSPP pipes on sc.ctl reading the ABL framebuffer. */
	const uint32_t ctl_fetch = dpu_rd(DPU_CTL(sc.ctl) + 0xfcu);
	const uint64_t min_fb_bytes = MAX(fb_bytes, (uint64_t)w * (uint64_t)h * 4ull);
	sc.npipes = 0;
	sc.flush_mask = 1u << 17; /* CTL active flush bit */
	for (unsigned p = 0; p < sizeof(dpu_sspp) / sizeof(dpu_sspp[0]) && sc.npipes < SC_MAX_PIPES; p++) {
		if ((ctl_fetch & (1u << dpu_sspp[p].fetch_bit)) == 0u) {
			continue;
		}
		const uint32_t rec = DPU_MDP + dpu_sspp[p].base + DPU_REC0;
		const uint32_t a = dpu_rd(rec + SC_SRC0_ADDR);
		const uint32_t cur = dpu_rd(rec + SC_CURRENT0);
		const uint32_t ref = a ? a : cur;
		const uint32_t st_reg = dpu_rd(rec + SC_YSTRIDE0);
		const uint32_t stride = st_reg & 0xffffu;
		if (ref < fb_pa || ref >= fb_pa + min_fb_bytes || stride < 4u) {
			continue;
		}
		const uint32_t addr_off = (uint32_t)((uint64_t)ref - fb_pa);
		if (addr_off >= stride) {
			continue;
		}
		sc.pipes[sc.npipes++] = (struct sc_pipe){
			.name = dpu_sspp[p].name,
			.rec = rec,
			.orig_addr = ref,
			.addr_off = addr_off,
			.orig_stride = st_reg,
			.flush_bit = dpu_sspp[p].flush_bit,
		};
		sc.flush_mask |= 1u << dpu_sspp[p].flush_bit;
	}
	if (sc.npipes == 0u) {
		dpu_log("[PUDPU] scanout: no pipes on ctl%u (fetch %08x) match fb 0x%llx: CPU copy\n",
		    sc.ctl, ctl_fetch, (unsigned long long)fb_pa);
		return ENODEV;
	}

	/* 3. Union ALL active panel memory ranges across all SSPPs so nothing faults when SMMU turns on. */
	uint64_t lo = fb_pa, hi = fb_pa + min_fb_bytes;
	for (unsigned p = 0; p < sizeof(dpu_sspp) / sizeof(dpu_sspp[0]); p++) {
		const uint32_t b = DPU_MDP + dpu_sspp[p].base;
		for (unsigned r = 0; r < 2u; r++) {
			const uint32_t q = b + (r ? DPU_REC1 : DPU_REC0);
			const uint32_t ra = dpu_rd(q + SC_SRC0_ADDR);
			const uint32_t rs = dpu_rd(q + SC_YSTRIDE0) & 0xffffu;
			const uint32_t rh = dpu_rd(q + SC_SRC_SIZE) >> 16;
			if (ra != 0u && rs != 0u && rh != 0u && rh <= 4096u) {
				const uint64_t rend = (uint64_t)ra + (uint64_t)rs * (uint64_t)rh;
				if (rend <= 0x100000000ull && rend > (uint64_t)ra) {
					if (ra < lo && (lo - ra) <= (32ull << 20)) {
						lo = ra;
					}
					if (rend > hi && (rend - hi) <= (32ull << 20)) {
						hi = rend;
					}
				}
			}
		}
	}
	lo &= ~0xfffull;
	hi = (hi + 0xfffu) & ~0xfffull;
	if (hi > 0x100000000ull || (hi - lo) > (64ull << 20) ||
	    (hi > SC_SLOT_BASE && lo < SC_SLOT_BASE + (uint64_t)SC_SLOTS * SC_SLOT_BYTES)) {
		dpu_log("[PUDPU] scanout: bad panel range 0x%llx..0x%llx: CPU copy\n",
		    (unsigned long long)lo, (unsigned long long)hi);
		return ENODEV;
	}

	/* 4. Locate display SMR/S2CR bank in apps_smmu (prefer exact SID 0x800 mask 0x2). */
	const uint32_t id0 = sc_rd(0x20u), id1 = sc_rd(0x24u), id2 = sc_rd(0x28u), nsmr = id0 & 0xffu;
	const uint64_t page = (id1 & (1u << 31)) ? 0x10000ull : 0x1000ull;
	const uint64_t numpage = 1ull << (((id1 >> 28) & 7u) + 1u);
	sc.smr = ~0u;
	for (unsigned i = 0; i < nsmr; i++) {
		const uint32_t smr = sc_rd(0x800u + 4u * i), s2cr = sc_rd(0xc00u + 4u * i);
		if (!(smr & SC_SMR_VALID) || ((DPU_SID ^ smr) & ~(smr >> 16) & 0x7fffu) != 0u) {
			continue;
		}
		sc.smr = i;
		sc.panel_s2cr = s2cr;
		if ((smr & 0x7fffu) == DPU_SID && ((smr >> 16) & 0x7fffu) == 0x2u) {
			break;
		}
	}
	if (sc.smr == ~0u || ((sc.panel_s2cr >> 16) & 3u) != 0u) {
		dpu_log("[PUDPU] scanout: no translating SMR for 0x%x (smr=%u s2cr=%08x): CPU copy\n",
		    DPU_SID, sc.smr, sc.panel_s2cr);
		return ENODEV;
	}
	sc.bank = sc.panel_s2cr & 0xffu;
	sc.cb_off = (uint32_t)(numpage * page + sc.bank * page);
	if (sc.cb_off + 0x1000u > SC_SMMU_BYTES) {
		return ENODEV;
	}
	const uint32_t was_sctlr = sc_rd(sc.cb_off);
	const uint32_t was_actlr = sc_rd(sc.cb_off + 4u);
	const uint32_t was_cbar = sc_rd((uint32_t)(page + 4u * sc.bank));
	const uint32_t was_cba2r = sc_rd((uint32_t)(page + 0x800u + 4u * sc.bank));
	if (was_sctlr & 1u) {
		dpu_log("[PUDPU] scanout: bank %u already translating (sctlr %08x): CPU copy\n", sc.bank, was_sctlr);
		return ENODEV;
	}

	/* 5. Allocate contiguous 4K stage-1 table pool and build identity panel map. */
	if (kmem_alloc_contig(kernel_map, &sc.tva, SC_TABLE_PAGES * 0x1000u, PAGE_MASK, 0, 0,
	    KMA_DATA | KMA_ZERO | KMA_PERMANENT, VM_KERN_MEMORY_IOKIT) != KERN_SUCCESS) {
		dpu_log("[PUDPU] scanout: table pool alloc failed: CPU copy\n");
		return ENOMEM;
	}
	sc.tpa = ptoa_64(pmap_find_phys(kernel_pmap, (addr64_t)sc.tva));
	static const uint8_t oas_bits[16] = { 32u, 36u, 40u, 42u, 44u, 48u };
	const unsigned oas = MIN(((id2 >> 4) & 15u) < 6u ? oas_bits[(id2 >> 4) & 15u] : 32u, 40u);
	sc.tcfg = (ArmSmmu4KConfig){ 32u, oas, sc.tpa, (size_t)((hi - lo) / 0x1000u) };
	const ArmSmmu4KRange panel = { lo, lo, hi - lo, ArmSmmu4KRead, 0u, 2u };
	ArmSmmu4KStatus st = ArmSmmu4KBuild(&sc.tcfg, &panel, 1u, (uint64_t *)sc.tva, SC_TABLE_PAGES, &sc.tables);
	if (st != ArmSmmu4KSuccess) {
		dpu_log("[PUDPU] scanout: ArmSmmu4KBuild failed (%d): CPU copy\n", (int)st);
		return EINVAL;
	}
	sc.tnext = (unsigned)sc.tables.table_pages;
	clean_dcache64((addr64_t)sc.tpa, SC_TABLE_PAGES * 0x1000u, TRUE);

	sc.mmio.mapping = (volatile unsigned char *)sc.smmu;
	sc.mmio.bytes = SC_SMMU_BYTES;
	if (ArmSmmu4KBindMmio(&sc.mmio, &sc.io) != ArmSmmu4KSuccess) {
		return EIO;
	}

	dpu_log("[PUDPU] scanout init: ctl%u intf%u pipes=%u(%s%s%s) flush=%08x panel=0x%llx..0x%llx bank=%u tbl=%zu oas=%u\n",
	    sc.ctl, sc.intf, sc.npipes, sc.pipes[0].name,
	    sc.npipes > 1u ? "+" : "", sc.npipes > 1u ? sc.pipes[1].name : "",
	    sc.flush_mask, (unsigned long long)lo, (unsigned long long)hi, sc.bank, sc.tables.table_pages, oas);
	pudding_log_pump();

	/* Enable Video Mode frame/line counter if timing engine is running and counter was off. */
	const uint32_t intf_base = DPU_INTF(sc.intf);
	if ((dpu_rd(intf_base + 0x0u) & 1u) != 0u && dpu_rd(intf_base + 0xa8u) == 0u) {
		dpu_wr(intf_base + 0xa8u, 1u);
		__asm__ volatile ("dsb sy" ::: "memory");
	}
	const uint32_t f0 = dpu_rd(intf_base + 0xacu);
	const uint32_t l0 = dpu_rd(intf_base + 0xb0u);
	const uint32_t tear0 = dpu_rd(intf_base + 0x2b0u);

	sc_wr(sc.cb_off + 4u, SC_ACTLR);
	sc.ctx = (ArmSmmu4KContextConfig){ &sc.tcfg, NULL, &sc.tables, NULL, id0, id2, 1u, 0u, 0u, 0u };
	ArmSmmu4KProgramResult prog;
	st = ArmSmmu4KProgramDisabledContext(&sc.io, sc.bank, &sc.ctx, 1000u, &prog);
	IOSleep(100);

	const uint32_t fsr = sc_rd(sc.cb_off + 0x58u);
	const uint32_t f1 = dpu_rd(intf_base + 0xacu);
	const uint32_t l1 = dpu_rd(intf_base + 0xb0u);
	const uint32_t tear1 = dpu_rd(intf_base + 0x2b0u);
	const bool alive = (f1 != f0) || (l1 != l0) || (tear1 != tear0);

	dpu_log("[PUDPU] bank %u 100ms: st=%d sctlr=%08x ttbr0=0x%llx fsr=%08x far=%08x%08x f=%u->%u l=%u->%u t=%u->%u\n",
	    sc.bank, (int)st, prog.readback.sctlr, (unsigned long long)prog.readback.ttbr0, fsr,
	    sc_rd(sc.cb_off + 0x64u), sc_rd(sc.cb_off + 0x60u), f0, f1, l0, l1, tear0, tear1);
	if (st != ArmSmmu4KSuccess || (fsr & SC_FSR_FAULT) != 0u || !alive) {
		sc_wr(sc.cb_off, was_sctlr);
		sc_wr(sc.cb_off + 4u, was_actlr);
		sc_wr((uint32_t)(page + 4u * sc.bank), was_cbar);
		sc_wr((uint32_t)(page + 0x800u + 4u * sc.bank), was_cba2r);
		if (fsr) {
			sc_wr(sc.cb_off + 0x58u, fsr);
		}
		dpu_log("[PUDPU] scanout rollback: bank %u restored (sctlr=%08x): CPU copy\n",
		    sc.bank, sc_rd(sc.cb_off));
		pudding_log_pump();
		return EIO;
	}

	sc.on_panel = true;
	sc.ready = true;
	dpu_log("[PUDPU] scanout READY on bank %u (%u pipes, flush %08x)\n", sc.bank, sc.npipes, sc.flush_mask);
	pudding_log_pump();
	return 0;
}

uint32_t pudding_scanout_map(const uint64_t *pages, uint32_t npages);
uint32_t
pudding_scanout_map(const uint64_t *pages, uint32_t npages)
{
	if (!sc.ready || !pages || npages == 0u || npages > SC_SLOT_BYTES / 0x1000u) {
		return 0;
	}
	for (unsigned i = 0; i < SC_SLOTS; i++) {
		if (!sc.slot_used[i]) {
			const uint32_t iova = SC_SLOT_BASE + i * SC_SLOT_BYTES;
			if (!sc_map(iova, pages, npages)) {
				sc_unmap(iova, npages);
				return 0;
			}
			sc.slot_used[i] = true;
			return iova;
		}
	}
	return 0;
}

void pudding_scanout_unmap(uint32_t iova, uint32_t npages);
void
pudding_scanout_unmap(uint32_t iova, uint32_t npages)
{
	if (!sc.smmu || !sc.tva || iova < SC_SLOT_BASE || iova >= SC_SLOT_BASE + SC_SLOTS * SC_SLOT_BYTES) {
		return;
	}
	if (sc.ready) {
		sc_unmap(iova, npages);
	}
	sc.slot_used[(iova - SC_SLOT_BASE) / SC_SLOT_BYTES] = false;
}

bool pudding_scanout_show(uint32_t addr, uint32_t stride);
bool
pudding_scanout_show(uint32_t addr, uint32_t stride)
{
	if (!sc.ready || addr < SC_SLOT_BASE || stride < 4u || stride >= 0x10000u || !sc_flush_idle()) {
		return false;
	}
	for (unsigned p = 0; p < sc.npipes; p++) {
		dpu_wr(sc.pipes[p].rec + SC_SRC0_ADDR, addr + sc.pipes[p].addr_off);
		dpu_wr(sc.pipes[p].rec + SC_YSTRIDE0, (sc.pipes[p].orig_stride & ~0xffffu) | (stride & 0xffffu));
	}
	__asm__ volatile ("dsb sy" ::: "memory");
	dpu_wr(DPU_CTL(sc.ctl) + 0x18u, sc.flush_mask);
	sc.on_panel = false;
	sc.shows++;
	return true;
}

bool pudding_scanout_panel(void);
bool
pudding_scanout_panel(void)
{
	if (!sc.ready || sc.on_panel) {
		return true;
	}
	if (!sc_flush_idle()) {
		return false;
	}
	sc_restore_panel_pipes();
	return true;
}

static bool
sc_pipes_at(uint32_t addr)
{
	if ((dpu_rd(DPU_CTL(sc.ctl) + 0x18u) & sc.flush_mask) != 0u) {
		return false;
	}
	for (unsigned p = 0; p < sc.npipes; p++) {
		const uint32_t want = addr ? (addr + sc.pipes[p].addr_off) : sc.pipes[p].orig_addr;
		if (dpu_rd(sc.pipes[p].rec + SC_CURRENT0) != want) {
			return false;
		}
	}
	return true;
}

/* Wait up to limit_ms for hardware VSYNC to latch addr (0 = panel memory); roll back on any SMMU fault. */
bool pudding_scanout_wait(uint32_t addr, uint32_t limit_ms);
bool
pudding_scanout_wait(uint32_t addr, uint32_t limit_ms)
{
	if (!sc.ready) {
		return addr == 0u;
	}
	for (unsigned step = 0; step < 10u + limit_ms; step++) {
		const uint32_t fsr = sc_rd(sc.cb_off + 0x58u);
		if (fsr & SC_FSR_FAULT) {
			sc.faults++;
			dpu_log("[PUDPU] FAULT fsr=%08x far=%08x%08x fsynr0=%08x shows=%llu -> CPU fallback\n",
			    fsr, sc_rd(sc.cb_off + 0x64u), sc_rd(sc.cb_off + 0x60u), sc_rd(sc.cb_off + 0x68u),
			    (unsigned long long)sc.shows);
			sc_wr(sc.cb_off + 0x58u, fsr);
			sc_restore_panel_pipes();
			sc.ready = false;
			pudding_log_pump();
			return false;
		}
		if (sc_pipes_at(addr)) {
			sc.last_latch_line = dpu_rd(DPU_INTF(sc.intf) + 0xb0u);
			return true;
		}
		if (step < 10u) {
			delay(50);
		} else {
			IOSleep(1);
		}
	}
	sc.timeouts++;
	if (sc.timeouts <= 4u) {
		const uint32_t want0 = addr ? (addr + sc.pipes[0].addr_off) : sc.pipes[0].orig_addr;
		dpu_log("[PUDPU] wait timeout #%llu want=%08x cur0=%08x fl=%08x f=%u l=%u shows=%llu\n",
		    (unsigned long long)sc.timeouts, want0, dpu_rd(sc.pipes[0].rec + SC_CURRENT0),
		    dpu_rd(DPU_CTL(sc.ctl) + 0x18u), dpu_rd(DPU_INTF(sc.intf) + 0xacu),
		    dpu_rd(DPU_INTF(sc.intf) + 0xb0u), (unsigned long long)sc.shows);
		pudding_log_pump();
	}
	/* If the very first scanout flip(s) fail to latch on hardware, roll back cleanly to CPU copy. */
	if (addr != 0u && sc.shows <= 2u) {
		dpu_log("[PUDPU] initial flip failed to latch -> disabling scanout (CPU copy fallback)\n");
		sc_restore_panel_pipes();
		sc.ready = false;
		pudding_log_pump();
	}
	return false;
}

bool pudding_scanout_ready(void);
bool
pudding_scanout_ready(void)
{
	return sc.ready;
}

void pudding_scanout_counts(uint64_t *shows, uint64_t *faults);
void
pudding_scanout_counts(uint64_t *shows, uint64_t *faults)
{
	if (shows) {
		*shows = sc.shows;
	}
	if (faults) {
		*faults = sc.faults;
	}
}

uint32_t pudding_scanout_line(void);
uint32_t
pudding_scanout_line(void)
{
	return sc.last_latch_line;
}
