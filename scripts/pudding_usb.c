/*
 * Pudding (Xiaomi 17, SM8850) DWC3 USB controller audit & live CDC ACM serial driver.
 * Hardware verified live on 3673e165:
 *   GCC  @ 0x00139000: bcr=0x0, gdscr=0xfa22f800, all 5 CBCRs=0x8000001 (clocked ON from ABL)
 *   SMMU @ 0x15000000: USB SID 0x40 unmatched at handoff (QcomUsbBypass claims free SMR + CB)
 *   DWC3 @ 0x0a600000: id=0x33313130 (3.11a), gctl=0x102005 (Device), dctl=0x10f00000, dsts=0xd3a374
 *
 * Boot-arg:
 *   pudding_usb=0  off
 *   pudding_usb=1  read-only GCC / SMMU / DWC3 hardware audit only
 *   pudding_usb=2  (default) audit + live DWC3 USB CDC ACM serial console (VID 0x1209 PID 0x316d)
 */
#include <sys/param.h>
#include <sys/systm.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include <machine/machine_routines.h>
#include <vm/pmap.h>
#include <pexpert/pexpert.h>
#include <stdarg.h>
#include "vendor/qcomusb/include/QcomXnuUsbDebug.h"

extern vm_offset_t ml_io_map_unmappable(vm_offset_t, vm_size_t, uint32_t);
extern kern_return_t thread_terminate(thread_t);
extern void pudding_fbcon_mark(const char *);
extern void pudding_log_set_usb_sink(void (*fn)(const char *, size_t));

#define PU_GCC_PA   0x00139000u
#define PU_GCC_LEN  0x1000u
#define PU_SMMU_PA  0x15000000u
#define PU_DWC3_PA  0x0a60c000u
#define PU_DWC3_LEN 0x1000u
#define PU_SID      0x40u
#define PU_UFS_SID  0x60u

static bool pu_started;
static int pu_chan;
static vm_offset_t pu_dwc_va;
static vm_offset_t pu_qscr_va;
static vm_offset_t pu_smmu_va;
static uint32_t pu_smmu_pages;
static uint32_t pu_smmu_bank;
static uint32_t pu_last_soffn;
static bool pu_soffn_init;

static void
pu_log(const char *fmt, ...)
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
pu_rd(vm_offset_t base, uint32_t off)
{
	uint32_t v = *(volatile uint32_t *)(base + off);
	__asm__ volatile("dmb oshld" ::: "memory");
	return v;
}

bool pudding_usb_host_connected(void);
bool
pudding_usb_host_connected(void)
{
	if (!pu_dwc_va) {
		return false;
	}
	uint32_t dctl = pu_rd(pu_dwc_va, 0x704u);
	uint32_t dsts = pu_rd(pu_dwc_va, 0x70cu);
	/* Must have RUN_STOP=1, DEVCTRLHLT=0, and USBLNKST==0 (U0/On in HS/FS). */
	if (!(dctl & (1u << 31)) || (dsts & (1u << 22))) {
		pu_soffn_init = false;
		return false;
	}
	uint32_t lnkst = (dsts >> 18) & 0xfu;
	if (lnkst != 0u) {
		pu_soffn_init = false;
		return false;
	}
	uint32_t soffn = (dsts >> 3) & 0x3fffu;
	if (pu_soffn_init && soffn != pu_last_soffn) {
		pu_last_soffn = soffn;
		return true;
	}
	pu_last_soffn = soffn;
	pu_soffn_init = true;
	/* Confirm host SOF frames are actively ticking (125 us HS / 1 ms FS). */
	delay(1500);
	uint32_t dsts2 = pu_rd(pu_dwc_va, 0x70cu);
	uint32_t lnkst2 = (dsts2 >> 18) & 0xfu;
	uint32_t soffn2 = (dsts2 >> 3) & 0x3fffu;
	pu_last_soffn = soffn2;
	return (lnkst2 == 0u && soffn2 != soffn);
}

static void
pu_sleep_ms(uint32_t ms)
{
	uint64_t deadline = 0;
	clock_interval_to_deadline(ms, NSEC_PER_MSEC, &deadline);
	(void)assert_wait_deadline(&pu_chan, THREAD_UNINT, deadline);
	thread_block(THREAD_CONTINUE_NULL);
}

static void
pu_smmu_audit(vm_offset_t smmu, uint32_t nsmr, uint16_t sid, const char *tag)
{
	int slot = -1;
	uint32_t smr_v = 0, s2cr_v = 0;
	for (uint32_t i = 0; i < nsmr; i++) {
		uint32_t smr = pu_rd(smmu, 0x800u + 4u * i);
		if (!(smr & 0x80000000u)) continue;
		uint32_t mask = (smr >> 16) & 0x7fffu;
		if (((smr ^ sid) & 0x7fffu & ~mask) == 0) {
			slot = (int)i;
			smr_v = smr;
			s2cr_v = pu_rd(smmu, 0xc00u + 4u * i);
			break;
		}
	}
	pu_log("[PUUSB] smmu %s sid=0x%x slot=%d smr=0x%x s2cr=0x%x\n", tag, sid, slot, smr_v, s2cr_v);
}

static void
pu_cdc_sink(const char *s, size_t len)
{
	(void)qcom_usb_debug_write(s, len);
}

static void
pu_cdc_poll_thread(void *arg, wait_result_t res)
{
	(void)arg;
	(void)res;
	uint32_t ticks = 0;
	uint32_t reports = 0;
	for (;;) {
		qcom_usb_debug_poll();
		ticks++;
		if (reports < 2u && (ticks == 1000u || ticks == 3000u)) {
			struct qcom_usb_debug_status st = {};
			qcom_usb_debug_get_status(&st);
			if (st.phase == QCOM_USB_DEBUG_IO_FAILED || st.phase == QCOM_USB_DEBUG_STOPPED) {
				pudding_log_set_usb_sink(NULL);
				pu_log("[PUUSB] cdc stopped phase=%u err=%u core=%d\n",
				    st.phase, st.error, st.core_result);
				break;
			}
			uint32_t dctl = pu_dwc_va ? pu_rd(pu_dwc_va, 0x704u) : 0u;
			uint32_t dsts = pu_dwc_va ? pu_rd(pu_dwc_va, 0x70cu) : 0u;
			uint32_t epena = pu_dwc_va ? pu_rd(pu_dwc_va, 0x720u) : 0u;
			uint32_t evcnt = pu_dwc_va ? pu_rd(pu_dwc_va, 0x40cu) : 0u;
			uint32_t qscr = pu_qscr_va ? pu_rd(pu_qscr_va, 0x810u) : 0u;
			uint32_t gfsr = pu_smmu_va ? pu_rd(pu_smmu_va, 0x48u) : 0u;
			uint32_t cbfsr = (pu_smmu_va && pu_smmu_pages && pu_smmu_bank < 128u) ?
			    pu_rd(pu_smmu_va, (pu_smmu_pages + pu_smmu_bank) * 4096u + 0x58u) : 0u;
			pu_log("[PUUSB] cdc live#%u polls=%u tr=%u(%u:%x/%x) acc=%llu rep=%llu txp=%llu dctl=%x dsts=%x ep=%x ev=%x qscr=%x gfsr=%x fsr=%x\n",
			    reports, st.poll_calls, st.traces, st.last_trace, st.trace_a, st.trace_b,
			    (unsigned long long)st.buffer_accepted,
			    (unsigned long long)st.buffer_replayed,
			    (unsigned long long)st.transport_pending,
			    dctl, dsts, epena, evcnt, qscr, gfsr, cbfsr);
			reports++;
		}
		pu_sleep_ms(1);
	}
	thread_terminate(current_thread());
}

void pudding_usb_init(void);
void
pudding_usb_init(void)
{
	uint32_t mode = 2u;
	if (pu_started) {
		return;
	}
	pu_started = true;
	(void)PE_parse_boot_argn("pudding_usb", &mode, sizeof(mode));
	if (!mode) {
		pu_log("[PUUSB] disabled\n");
		return;
	}

	/* 1. Read-only hardware audit (using kernel_map, zero io_submap cost). */
	vm_offset_t gcc = ml_io_map_unmappable(PU_GCC_PA, PU_GCC_LEN, VM_WIMG_IO);
	vm_offset_t smmu = ml_io_map_unmappable(PU_SMMU_PA, 0x100000u, VM_WIMG_IO);
	if (!gcc || !smmu) {
		pu_log("[PUUSB] map failed gcc=%d smmu=%d\n", gcc != 0, smmu != 0);
		return;
	}
	pu_smmu_va = smmu;
	uint32_t bcr = pu_rd(gcc, 0x000u);
	uint32_t gdscr = pu_rd(gcc, 0x004u);
	uint32_t c_core = pu_rd(gcc, 0x018u);
	uint32_t c_sleep = pu_rd(gcc, 0x028u);
	uint32_t c_utmi = pu_rd(gcc, 0x02cu);
	uint32_t c_iface = pu_rd(gcc, 0x090u);
	uint32_t c_aggr = pu_rd(gcc, 0x094u);
	pu_log("[PUUSB] gcc bcr=0x%x gdscr=0x%x clk=%x/%x/%x/%x/%x\n",
	    bcr, gdscr, c_core, c_iface, c_aggr, c_utmi, c_sleep);

	uint32_t cr0 = pu_rd(smmu, 0x00u);
	uint32_t cr2 = pu_rd(smmu, 0x08u);
	uint32_t idr0 = pu_rd(smmu, 0x20u);
	uint32_t idr1 = pu_rd(smmu, 0x24u);
	uint32_t nsmr = idr0 & 0xffu;
	if (nsmr > 128u) nsmr = 128u;
	pu_smmu_pages = 1u << (((idr1 >> 28) & 7u) + 1u);
	pu_log("[PUUSB] smmu cr0=0x%x cr2=0x%x gfsr=0x%x smr0..3=%x/%x/%x/%x\n",
	    cr0, cr2, pu_rd(smmu, 0x48u),
	    pu_rd(smmu, 0x800u), pu_rd(smmu, 0x804u), pu_rd(smmu, 0x808u), pu_rd(smmu, 0x80cu));
	pu_smmu_audit(smmu, nsmr, PU_SID, "usb");
	pu_smmu_audit(smmu, nsmr, PU_UFS_SID, "ufs");

	bool clocked = ((gdscr & 0x80000000u) != 0) && ((c_core & 0x80000000u) == 0) && ((bcr & 1u) == 0);
	if (!clocked) {
		pu_log("[PUUSB] dwc3 unclocked; skipped CDC init\n");
		return;
	}
	vm_offset_t dwc = ml_io_map_unmappable(PU_DWC3_PA, PU_DWC3_LEN, VM_WIMG_IO);
	pu_dwc_va = dwc;
	pu_qscr_va = ml_io_map_unmappable(0x0a6f8000u, 0x1000u, VM_WIMG_IO);
	if (dwc) {
		uint32_t id = pu_rd(dwc, 0x120u);
		uint32_t gctl = pu_rd(dwc, 0x110u);
		uint32_t dctl = pu_rd(dwc, 0x704u);
		uint32_t dsts = pu_rd(dwc, 0x70cu);
		pu_log("[PUUSB] dwc3 id=0x%x gctl=0x%x dctl=0x%x dsts=0x%x\n",
		    id, gctl, dctl, dsts);
	}

	if (mode < 2u) {
		return;
	}

	/* 2. Bring up live DWC3 USB CDC ACM serial synchronously (<2 ms; QUD_INIT_ENUM_WAIT_MS=0)
	 *    using private Stage-1 SMMU (IOVA 0x90000000 -> usb_dma PA) strictly before pudding_ufs. */
	int mapped = qcom_usb_debug_map();
	int ok = mapped ? qcom_usb_debug_init() : 0;
	struct qcom_usb_debug_status st = {};
	qcom_usb_debug_get_status(&st);
	pu_smmu_bank = st.domain_bank;
	pu_log("[PUUSB] cdc map=%d ok=%d ph=%u err=%u cr=%d qr=%u dm=%u dr=%u stg=%u slot=%u bank=%u iova=0x%llx dma=0x%llx\n",
	    mapped, ok, st.phase, st.error, st.core_result, st.qcom_result,
	    st.dma_mode, st.domain_result, st.domain_stage, st.domain_slot, st.domain_bank,
	    (unsigned long long)st.dma_iova, (unsigned long long)st.dma_pa);
	if (!ok) {
		pu_log("[PUUSB] cdc fail addr=0x%llx exp=0x%llx rb=0x%llx\n",
		    (unsigned long long)st.domain_last_address,
		    (unsigned long long)st.domain_last_expected,
		    (unsigned long long)st.domain_last_readback);
		return;
	}
	(void)qcom_usb_debug_control_start();
	pudding_log_set_usb_sink(pu_cdc_sink);
	static const char hello[] = "[PUUSB] Xiaomi 17 (pudding/SM8850) live USB CDC ACM console active\n";
	(void)qcom_usb_debug_write(hello, sizeof(hello) - 1);

	thread_t th;
	if (kernel_thread_start(pu_cdc_poll_thread, NULL, &th) == KERN_SUCCESS) {
		thread_deallocate(th);
	} else {
		pudding_log_set_usb_sink(NULL);
		pu_log("[PUUSB] cdc poll thread start failed\n");
	}
}
