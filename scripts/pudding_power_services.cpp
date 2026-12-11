/*
 * Pudding (Xiaomi 17, SM8850) Batch 3 IOKit power & display services:
 *   1. PuddingBattery (IOPMPowerSource subclass -> exports BQ27z561 gauge to iOS powerd/Status Bar)
 *   2. PuddingBacklight (IOService -> avoids OSMetaClass collision with 21H461's prelinked Root kext
 *      AppleARMPlatform::AppleARMBacklight while exposed as AppleARMBacklight to CoreBrightness via
 *      IOService/IOUserClient bridge + NativeSandboxGrantProcess so EDRServerStartService claims
 *      com.apple.libEDR; probes DSI0 0x09ac0000 and drives pudding_fb_dim perceptual dimming).
 *
 * Links strictly against built-in 21H461 XNU symbols (IOPMPowerSource, IOService, IOTimerEventSource)
 * and registers metaclasses normally via __mod_init_func at early IOStartIOKit (zero runtime preModLoad).
 */
#include <IOKit/IOService.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/pwr_mgt/IOPMPowerSource.h>
#include <libkern/c++/OSCollectionIterator.h>
#include <pexpert/pexpert.h>
#include <stdarg.h>

extern "C" {
vm_offset_t ml_io_map(vm_offset_t, vm_size_t);
void pudding_fbcon_mark(const char *);
void pudding_battery_init(void);
void pudding_usb_init(void);
void pudding_gpu_init(void);
void pudding_adreno_uc_probe(void);
void pudding_wifi_init(void);

struct pudding_battery_info {
	bool    valid;
	int32_t soc;
	int32_t voltage_mv;
	int32_t current_ma;
	int32_t temp_dc;
	int32_t rem_mah;
	int32_t full_mah;
	int32_t design_mah;
	int32_t cycles;
	int32_t health;
	uint16_t flags;
	bool    charging;
	bool    external;
	bool    full;
};
bool pudding_battery_get(struct pudding_battery_info *out, size_t size);

/* Shared perceptual pixel brightness scale (16..256; 256 = full ABL brightness) used by NativeLegacyDisplay. */
volatile uint32_t pudding_fb_dim = 256u;
}

static void
ps_log(const char *fmt, ...)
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

/* ---------------- Batch 3B: PuddingBattery (IOPMPowerSource) ---------------- */

class PuddingBattery : public IOPMPowerSource {
	OSDeclareDefaultStructors(PuddingBattery);
	IOWorkLoop *wl = nullptr;
	IOTimerEventSource *timer = nullptr;
	uint32_t updates = 0;
	uint32_t state_logs = 0;
	int last_ext = -1;
	int last_chg = -1;
	int last_soc = -1;

	void pollBattery(void);
	static void onTimer(OSObject *owner, IOTimerEventSource *src);
public:
	bool init(void) override;
	bool start(IOService *provider) override;
	void stop(IOService *provider) override;
	void free(void) override;
};

OSDefineMetaClassAndStructors(PuddingBattery, IOPMPowerSource);

bool
PuddingBattery::init(void)
{
	return IOPMPowerSource::init();
}

void
PuddingBattery::pollBattery(void)
{
	struct pudding_battery_info info = {};
	bool live = pudding_battery_get(&info, sizeof(info));
	if (!live) {
		/* Safe placeholder until first BQ27z561 GPI poll completes (~1s after boot). */
		info.soc = 80;
		info.voltage_mv = 4050;
		info.current_ma = -250;
		info.temp_dc = 300;
		info.rem_mah = 6048;
		info.full_mah = 7560;
		info.design_mah = 7560;
		info.cycles = 1;
		info.health = 100;
		info.charging = false;
		info.external = false;
		info.full = false;
	}
	setBatteryInstalled(true);
	setExternalConnected(info.external);
	setExternalChargeCapable(info.external);
	setIsCharging(info.charging);
	setCurrentCapacity((unsigned int)info.soc);
	setMaxCapacity(100u);
	setVoltage((unsigned int)info.voltage_mv);
	setAmperage(info.current_ma);
	setCycleCount((unsigned int)info.cycles);
	setTimeRemaining(info.charging ? 0 : 600);
	setAtWarnLevel(info.soc <= 20);
	setAtCriticalLevel(info.soc <= 5);

	setProperty("CurrentCapacity", (unsigned long long)info.soc, 32);
	setProperty("MaxCapacity", 100ULL, 32);
	setProperty("DesignCapacity", (unsigned long long)info.design_mah, 32);
	setProperty("NominalChargeCapacity", (unsigned long long)info.full_mah, 32);
	setProperty("AppleRawCurrentCapacity", (unsigned long long)info.rem_mah, 32);
	setProperty("AppleRawMaxCapacity", (unsigned long long)info.full_mah, 32);
	setProperty("Voltage", (unsigned long long)info.voltage_mv, 32);
	setProperty("InstantAmperage", (unsigned long long)(int64_t)info.current_ma, 32);
	setProperty("Temperature", (unsigned long long)(int64_t)(info.temp_dc * 10), 32);
	setProperty("FullyCharged", info.full ? kOSBooleanTrue : kOSBooleanFalse);
	setProperty("ExternalConnected", info.external ? kOSBooleanTrue : kOSBooleanFalse);
	setProperty("IsCharging", info.charging ? kOSBooleanTrue : kOSBooleanFalse);
	setProperty("BatteryInstalled", kOSBooleanTrue);
	updateStatus();
	updates++;
	bool changed = (last_ext != (info.external ? 1 : 0)) ||
	    (last_chg != (info.charging ? 1 : 0)) || (last_soc != info.soc);
	if (changed) {
		last_ext = info.external ? 1 : 0;
		last_chg = info.charging ? 1 : 0;
		last_soc = info.soc;
	}
	if (updates <= 4 || (changed && state_logs < 64)) {
		if (changed) state_logs++;
		ps_log("[PUBATT-IO] update=%u live=%d soc=%d%% v=%dmV i=%dmA ext=%d chg=%d\n",
		    updates, live ? 1 : 0, info.soc, info.voltage_mv, info.current_ma,
		    info.external ? 1 : 0, info.charging ? 1 : 0);
	}
}

void
PuddingBattery::onTimer(OSObject *owner, IOTimerEventSource *src)
{
	PuddingBattery *self = OSDynamicCast(PuddingBattery, owner);
	if (self) {
		self->pollBattery();
		if (src) {
			src->setTimeoutMS(3000);
		}
	}
}

bool
PuddingBattery::start(IOService *provider)
{
	if (!IOPMPowerSource::start(provider)) {
		return false;
	}
	setName("battery");
	setProperty("DeviceName", "bq27z561");
	setProperty("Manufacturer", "Xiaomi");
	pollBattery();
	wl = IOWorkLoop::workLoop();
	if (wl) {
		timer = IOTimerEventSource::timerEventSource(this, onTimer);
		if (timer && wl->addEventSource(timer) == kIOReturnSuccess) {
			timer->setTimeoutMS(2500);
		}
	}
	registerService();
	ps_log("[PUBATT-IO] registered IOPMPowerSource\n");
	return true;
}

void
PuddingBattery::stop(IOService *provider)
{
	if (timer && wl) {
		timer->cancelTimeout();
		wl->removeEventSource(timer);
	}
	OSSafeReleaseNULL(timer);
	OSSafeReleaseNULL(wl);
	IOPMPowerSource::stop(provider);
}

void
PuddingBattery::free(void)
{
	OSSafeReleaseNULL(timer);
	OSSafeReleaseNULL(wl);
	IOPMPowerSource::free();
}

/* ---------------- Batch 3C: AppleARMBacklight + DSI0 Probe ---------------- */

#define PUDDING_DSI0_PA     0x09ac0000u
#define PUDDING_BL_MIN      7u
#define PUDDING_BL_MAX      0x17feu

static vm_offset_t bl_dsi0;
static int bl_dsi_mode = -1;   /* -1 unprobed, 0 software-only, 1 cmd-mode hw, 2 vid-mode hw */
static uint32_t bl_logs;

static inline uint32_t
dsi_rd(uint32_t off)
{
	uint32_t v = *(volatile uint32_t *)(bl_dsi0 + off);
	__asm__ volatile("dmb oshld" ::: "memory");
	return v;
}

static inline void
dsi_wr(uint32_t off, uint32_t v)
{
	__asm__ volatile("dmb oshst" ::: "memory");
	*(volatile uint32_t *)(bl_dsi0 + off) = v;
	__asm__ volatile("dsb osh" ::: "memory");
}

static bool
pudding_dsi_send_bl(uint32_t level)
{
	if (bl_dsi_mode < 0) {
		uint32_t opt = 1u;
		(void)PE_parse_boot_argn("pudding_dsi_bl", &opt, sizeof(opt));
		bl_dsi_mode = 0;
		if (opt != 0) {
			bl_dsi0 = ml_io_map(PUDDING_DSI0_PA, 0x1000u);
			if (bl_dsi0) {
				uint32_t ctrl = dsi_rd(0x04u);
				uint32_t vid = dsi_rd(0x0cu);
				uint32_t dma = dsi_rd(0x3cu);
				uint32_t intr = dsi_rd(0x110u);
				ps_log("[PUBL] DSI0 ctrl=0x%x vid=0x%x dma=0x%x int=0x%x opt=%u\n",
				    ctrl, vid, dma, intr, opt);
				if ((ctrl & 5u) == 5u) {
					bl_dsi_mode = 1; /* DSI_EN + CMD_MODE_EN active (ABL ctrl=0x1f7) */
				} else if ((ctrl & 3u) == 3u && opt >= 2u) {
					bl_dsi_mode = 2; /* Explicit Video Mode BLLP opt-in */
				} else {
					ps_log("[PUBL] DSI0 cmd mode disabled (ctrl=0x%x); using perceptual software dim\n", ctrl);
				}
			}
		}
	}
	if (bl_dsi_mode == 0 || !bl_dsi0) {
		return false;
	}
	if (level < PUDDING_BL_MIN) level = PUDDING_BL_MIN;
	if (level > PUDDING_BL_MAX) level = PUDDING_BL_MAX;

	/* DCS Long Write 0x39, wc=3: 0x51, hi, lo (bl-inverted-dbv per dtbo-1.dts). */
	uint32_t prev_ctrl = dsi_rd(0x04u);
	if (bl_dsi_mode == 2 && !(prev_ctrl & 4u)) {
		dsi_wr(0x04u, prev_ctrl | 4u); /* Allow BLLP command mode DMA alongside video mode */
	}
	dsi_wr(0x110u, (dsi_rd(0x110u) & 0xeeffffffu) | 1u);
	dsi_wr(0x15cu, 0x30006u);
	dsi_wr(0x17cu, 0xc0390003u);
	dsi_wr(0x17cu, 0xff000000u | ((level & 0xffu) << 16) | (((level >> 8) & 0xffu) << 8) | 0x51u);
	dsi_wr(0x3cu, (dsi_rd(0x3cu) & 0x2bffffffu) | 0x10000000u);
	dsi_wr(0x390u, dsi_rd(0x390u) & ~2u);
	dsi_wr(0x4cu, 8u);
	dsi_wr(0x90u, 1u);
	bool done = false;
	for (int i = 0; i < 50000 && !done; i++) {
		if (dsi_rd(0x110u) & 1u) {
			done = true;
			break;
		}
		IODelay(1);
	}
	dsi_wr(0x15cu, 0u);
	dsi_wr(0x1ecu, 1u);
	IODelay(1);
	dsi_wr(0x1ecu, 0u);
	if (done) {
		dsi_wr(0x110u, (dsi_rd(0x110u) & 0xeeffffffu) | 1u);
	} else {
		bl_dsi_mode = 0;
	}
	if (bl_logs < 32u || !done) {
		ps_log("[PUBL] DSI0 dcs51 level=0x%x %s\n", level, done ? "ok" : "TIMEOUT->sw");
	}
	return done;
}

class PuddingBacklight : public IOService {
	OSDeclareDefaultStructors(PuddingBacklight);
public:
	IOReturn setProperties(OSObject *properties) override;
	void publishParameters(void);
};

OSDefineMetaClassAndStructors(PuddingBacklight, IOService);

static void
bl_add_param(OSDictionary *params, const char *key, uint32_t lo, uint32_t hi, uint32_t val)
{
	OSDictionary *d = OSDictionary::withCapacity(3);
	if (!d) return;
	const char *names[3] = {"min", "max", "value"};
	uint32_t vals[3] = {lo, hi, val};
	for (int i = 0; i < 3; i++) {
		OSNumber *n = OSNumber::withNumber(vals[i], 32);
		if (n) {
			d->setObject(names[i], n);
			n->release();
		}
	}
	params->setObject(key, d);
	d->release();
}

void
PuddingBacklight::publishParameters(void)
{
	OSDictionary *params = OSDictionary::withCapacity(2);
	if (params) {
		bl_add_param(params, "brightness", 0u, 65536u, 65536u);
		bl_add_param(params, "brightness-nits", 2u << 16, 500u << 16, 500u << 16);
		setProperty("IODisplayParameters", params);
		params->release();
	}
	setProperty("backlight-control", kOSBooleanTrue);
	setProperty("user-accessible-max-nits", 500ULL, 32);
	setProperty("edr-max-nits", 500ULL, 32);
	setProperty("NativeSandboxGrantProcess", "backboardd,SpringBoard");
}

static bool
bl_extract_num(OSObject *o, uint64_t *out)
{
	OSNumber *n = OSDynamicCast(OSNumber, o);
	OSDictionary *d = OSDynamicCast(OSDictionary, o);
	if (!n && d) {
		n = OSDynamicCast(OSNumber, d->getObject("value"));
	}
	if (!n) return false;
	*out = n->unsigned64BitValue();
	return true;
}

static void
bl_apply(const OSSymbol *key, OSObject *o, int depth)
{
	uint64_t v = 0;
	bool num = bl_extract_num(o, &v);
	if (bl_logs < 32u) {
		bl_logs++;
		if (num) {
			ps_log("[PUBL] %s%s=%llu\n", depth ? "  " : "", key->getCStringNoCopy(), (unsigned long long)v);
		}
	}
	/* CoreBrightness writes "brightness" (0..65536; 32768 at first boot) alongside
	 * brightness-nits / backlight-level / DisplayBrightness which can be 0: only top-level
	 * "brightness" drives dimming, clamped >= 32 so the display never accidentally blacks out. */
	uint64_t frac = ~0ULL; /* 0..65536 */
	if (num && key->isEqualTo("brightness") && depth == 0) {
		frac = v;
	}
	if (frac != ~0ULL) {
		if (frac > 65536ULL) frac = 65536ULL;
		uint32_t level = PUDDING_BL_MIN +
		    (uint32_t)(((uint64_t)(PUDDING_BL_MAX - PUDDING_BL_MIN) * frac * frac) / (65536ULL * 65536ULL));
		if (pudding_dsi_send_bl(level)) {
			pudding_fb_dim = 256u;
			return;
		}
		/* Perceptual gamma sqrt curve -> 32..256 */
		uint64_t x = frac << 16;
		uint64_t r = 0;
		for (uint64_t bit = 1ULL << 32; bit; bit >>= 2) {
			if (x >= r + bit) {
				x -= r + bit;
				r = (r >> 1) + bit;
			} else {
				r >>= 1;
			}
		}
		uint32_t dim = (uint32_t)(r >> 8);
		if (dim < 32u) dim = 32u;
		if (dim > 256u) dim = 256u;
		pudding_fb_dim = dim;
		if (bl_logs <= 32u) {
			ps_log("[PUBL] -> dim=%u/256\n", dim);
		}
		return;
	}
	OSDictionary *d = OSDynamicCast(OSDictionary, o);
	if (d && depth == 0) {
		OSCollectionIterator *it = OSCollectionIterator::withCollection(d);
		const OSSymbol *k = nullptr;
		while (it && (k = OSDynamicCast(OSSymbol, it->getNextObject()))) {
			bl_apply(k, d->getObject(k), 1);
		}
		OSSafeReleaseNULL(it);
	}
}

IOReturn
PuddingBacklight::setProperties(OSObject *properties)
{
	OSDictionary *d = OSDynamicCast(OSDictionary, properties);
	if (!d) return kIOReturnBadArgument;
	OSCollectionIterator *it = OSCollectionIterator::withCollection(d);
	const OSSymbol *k = nullptr;
	while (it && (k = OSDynamicCast(OSSymbol, it->getNextObject()))) {
		bl_apply(k, d->getObject(k), 0);
	}
	OSSafeReleaseNULL(it);
	return kIOReturnSuccess;
}

extern "C" void pudding_power_services_probe(void);
extern "C" void
pudding_power_services_probe(void)
{
	static bool started = false;
	if (started) return;
	started = true;

	IOService *root = IOService::getServiceRoot();

	/* 1. Start BQ27z561 GPI polling thread and publish PuddingBattery (IOPMPowerSource). */
	pudding_battery_init();
	PuddingBattery *batt = new PuddingBattery;
	if (batt) {
		if (!batt->init() || !root || !batt->attach(root) || !batt->start(root)) {
			ps_log("[PUBATT-IO] start failed\n");
		}
		batt->release();
	}

	/* 2. Publish PuddingBacklight (avoids kOSMetaClassDuplicateClass with prelinked Root kext
	 *    AppleARMPlatform::AppleARMBacklight; bridged as AppleARMBacklight in IOService + IOUserClient
	 *    so CoreBrightness IOObjectConformsTo succeeds and claims com.apple.libEDR). */
	PuddingBacklight *bl = new PuddingBacklight;
	if (bl) {
		if (bl->init() && root && bl->attach(root) && bl->start(root)) {
			bl->setName("backlight");
			bl->publishParameters();
			bl->registerService();
			ps_log("[PUBL] PuddingBacklight registered\n");
			/* Probe DSI0 once safely without changing ABL brightness yet. */
			uint32_t opt = 1u;
			(void)PE_parse_boot_argn("pudding_dsi_bl", &opt, sizeof(opt));
			if (opt) {
				vm_offset_t m = ml_io_map(PUDDING_DSI0_PA, 0x1000u);
				if (m) {
					bl_dsi0 = m;
					uint32_t ctrl = dsi_rd(0x04u), vid = dsi_rd(0x0cu);
					uint32_t dma = dsi_rd(0x3cu), intr = dsi_rd(0x110u);
					bl_dsi_mode = ((ctrl & 5u) == 5u) ? 1 : (((ctrl & 3u) == 3u && opt >= 2u) ? 2 : 0);
					ps_log("[PUBL] boot DSI0 ctrl=0x%x vid=0x%x dma=0x%x int=0x%x mode=%d\n",
					    ctrl, vid, dma, intr, bl_dsi_mode);
				}
			}
		} else {
			ps_log("[PUBL] PuddingBacklight start failed\n");
		}
		bl->release();
	}

	/* 3. Start SM8850 DWC3 USB audit + live CDC ACM console (default pudding_usb=2). */
	pudding_usb_init();

	/* 4. Start Adreno 840v2 Levels 1-15 GPU engine + NativeAdreno ABI v1 IOKit UserClient. */
	pudding_gpu_init();
	pudding_adreno_uc_probe();

	/* 5. Start WCN7860 Peach v2 Wi-Fi driver (opt-in via pudding_wifi=1 or 2). */
	pudding_wifi_init();
}
