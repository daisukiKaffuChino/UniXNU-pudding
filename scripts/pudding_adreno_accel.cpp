/*
 * Pudding (Xiaomi 17, SM8850, iPadOS 17.7.11 21H461) late-staged AGXAccelerator.
 *
 * Subclasses 21H461's prelinked com.apple.iokit.IOGPUFamily IOAcceleratorES base
 * (qualified in UniXNU/scripts/data/ioaccelerator-base-abi.json: 136 bytes, 168 vtable
 * slots, zero operational overrides over IOService).
 *
 * CRITICAL: This translation unit MUST be compiled with compile_late() so its static
 * initializer (__GLOBAL__sub_I_pudding_adreno_accel.cpp) is stripped from
 * __DATA,__mod_init_func and invoked ONLY after OSKextLoadKextWithIdentifier(
 * "com.apple.iokit.IOGPUFamily") succeeds at runtime (and only when boot-arg
 * pandora_gpu_metal=1 or pudding_gpu_metal=1 is set). Running AGXAccelerator's
 * OSMetaClass constructor during early IOStartIOKit() before IOGPUFamily loads
 * references an unconstructed IOAcceleratorES::gMetaClass and panics early boot.
 */
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <libkern/c++/OSMetaClass.h>
#include <libkern/c++/OSSymbol.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>
#include <stdarg.h>
#include "vendor/adreno/OriginalAcceleratorABI.h"

extern "C" {
extern kmod_info_t g_kernel_kmod_info;
extern kern_return_t OSKextLoadKextWithIdentifier(const char *);
void pudding_fbcon_mark(const char *);
IOReturn pudding_gpu_new_client(IOService *owner, task_t owningTask, void *securityID,
    UInt32 type, IOUserClient **handler);
void pudding_adreno_accel_static_init(void) __asm__("__GLOBAL__sub_I_pudding_adreno_accel.cpp");
void pudding_adreno_accel_probe(IOService *root);
}

static void
accel_log(const char *fmt, ...)
{
	char buf[256];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	if (n > 0) {
		pudding_fbcon_mark(buf);
	}
}

class AGXAccelerator : public IOAcceleratorES {
	OSDeclareDefaultStructors(AGXAccelerator);

public:
	bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
	IOReturn newUserClient(task_t owningTask, void *securityID, UInt32 type,
	    OSDictionary *properties, IOUserClient **handler) APPLE_KEXT_OVERRIDE;
};

OSDefineMetaClassAndStructors(AGXAccelerator, IOAcceleratorES);

bool
AGXAccelerator::start(IOService *provider)
{
	if (!IOService::start(provider)) {
		return false;
	}
	setName("NativeAdrenoGpu");
	setProperty("MetalPluginName", "NativeAdrenoMetal");
	setProperty("MetalPluginClassName", "NativeAdrenoMetalDevice");
	setProperty("NativeSandboxGrantProcess",
	    "backboardd,SpringBoard,PosterBoard,iconservicesagent,WidgetRenderer_Default");
	registerService();
	accel_log("[PUGPU-UC] AGXAccelerator (21H461 IOAcceleratorES) registered\n");
	return true;
}

IOReturn
AGXAccelerator::newUserClient(task_t owningTask, void *securityID, UInt32 type,
    __unused OSDictionary *properties, IOUserClient **handler)
{
	return pudding_gpu_new_client(this, owningTask, securityID, type, handler);
}

extern "C" void
pudding_adreno_accel_probe(IOService *root)
{
	static bool started = false;
	if (started) {
		return;
	}
	started = true;

	kern_return_t kextRc = OSKextLoadKextWithIdentifier("com.apple.iokit.IOGPUFamily");
	accel_log("[PUGPU-UC] IOGPUFamily load rc=0x%x\n", (unsigned)kextRc);
	if (kextRc != KERN_SUCCESS) {
		return;
	}

	const OSSymbol *sym = OSSymbol::withCString("IOAcceleratorES");
	const OSMetaClass *meta = sym ? OSMetaClass::getMetaClassWithName(sym) : nullptr;
	OSSafeReleaseNULL(sym);
	if (!meta || meta != &IOAcceleratorES::gMetaClass || meta->getClassSize() != sizeof(IOAcceleratorES)) {
		accel_log("[PUGPU-UC] IOAcceleratorES metaclass mismatch (meta=%p expected=%p size=%u)\n",
		    meta, &IOAcceleratorES::gMetaClass, meta ? (unsigned)meta->getClassSize() : 0u);
		return;
	}

	void *handle = OSMetaClass::preModLoad(g_kernel_kmod_info.name);
	if (!handle) {
		accel_log("[PUGPU-UC] AGXAccelerator preModLoad failed\n");
		return;
	}
	pudding_adreno_accel_static_init();
	kern_return_t metaRc = OSMetaClass::postModLoad(handle);
	if (metaRc != KERN_SUCCESS) {
		accel_log("[PUGPU-UC] AGXAccelerator postModLoad rc=0x%x\n", (unsigned)metaRc);
		return;
	}

	AGXAccelerator *accelerator = new AGXAccelerator;
	if (accelerator == nullptr) {
		accel_log("[PUGPU-UC] AGXAccelerator alloc failed\n");
		return;
	}
	bool attached = false;
	bool ok = false;
	if (accelerator->metaCast("IOAcceleratorES") != nullptr &&
	    accelerator->metaCast("IOService") != nullptr &&
	    accelerator->init() && root != nullptr) {
		attached = accelerator->attach(root);
		if (attached) {
			ok = accelerator->start(root);
		}
	}
	if (!ok) {
		if (attached) {
			accelerator->detach(root);
		}
		accel_log("[PUGPU-UC] AGXAccelerator start failed\n");
	}
	accelerator->release();
}
