/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Pudding (Xiaomi 17, SM8850, iPadOS 17.7.11 21H461) IOKit WLAN registry bridge.
 * Adapted from u0er/unixnu-wcn7860-wifidriver PeachWLAN.cpp.
 *
 * 21H461 prelinked kernel contains no IONetworkingFamily/IO80211Family kexts,
 * so IONetworkController, IO80211Controller, IONetworkInterface, IONetworkStack,
 * and IONetworkStackUserClient are defined cleanly once here (inheriting only
 * core XNU IOService and IOUserClient).
 */
#include <sys/errno.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOKitKeys.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <kern/thread.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSKext.h>
#include <libkern/c++/OSSerialize.h>
#include <pexpert/pexpert.h>
#include <sys/proc.h>
#include <stdarg.h>

extern "C" void pudding_fbcon_mark(const char *);
extern "C" void pudding_log_pump(void);

static void
wlan_log(const char *fmt, ...)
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

class IONetworkController : public IOService {
	OSDeclareDefaultStructors(IONetworkController);
};
class IO80211Controller : public IONetworkController {
	OSDeclareDefaultStructors(IO80211Controller);
};
class IONetworkInterface : public IOService {
	OSDeclareDefaultStructors(IONetworkInterface);
};
class IO80211Interface : public IONetworkInterface {
	OSDeclareDefaultStructors(IO80211Interface);
public:
	virtual IOReturn newUserClient(task_t owningTask, void *securityID, UInt32 type,
	    OSDictionary *properties, IOUserClient **handler) APPLE_KEXT_OVERRIDE;
};

OSDefineMetaClassAndStructors(IONetworkController, IOService);
OSDefineMetaClassAndStructors(IO80211Controller, IONetworkController);
OSDefineMetaClassAndStructors(IONetworkInterface, IOService);
OSDefineMetaClassAndStructors(IO80211Interface, IONetworkInterface);

IOReturn
IO80211Interface::newUserClient(task_t, void *, UInt32 type, OSDictionary *, IOUserClient **)
{
	static unsigned logged;
	if (logged++ < 6u) {
		char name[32];
		proc_selfname(name, sizeof(name));
		wlan_log("[PUWIFI] IO80211Interface userClient type=%u by %s -> unsupported (ioctl fallback)\n",
		    (unsigned)type, name);
	}
	return kIOReturnUnsupported;
}

class IONetworkStack : public IOService {
	OSDeclareDefaultStructors(IONetworkStack);
};
class IONetworkStackUserClient : public IOUserClient {
	OSDeclareDefaultStructors(IONetworkStackUserClient);
public:
	virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
	virtual IOReturn clientClose(void) APPLE_KEXT_OVERRIDE;
	virtual IOReturn setProperties(OSObject *properties) APPLE_KEXT_OVERRIDE;
};

OSDefineMetaClassAndStructors(IONetworkStack, IOService);
OSDefineMetaClassAndStructors(IONetworkStackUserClient, IOUserClient);

static void
network_quiet_diagnostic(void *, wait_result_t)
{
	IOService *root = IOService::getServiceRoot();
	(void)root->waitQuiet(45000000000ULL);
	wlan_log("[PUWIFI] registry busy after network discovery %u\n", root->getBusyState());
	IORegistryIterator *iter = IORegistryIterator::iterateOver(root,
	    gIOServicePlane, kIORegistryIterateRecursively);
	if (iter) {
		IOService *service;
		while ((service = OSDynamicCast(IOService, iter->getNextObject()))) {
			if (service->getBusyState()) {
				wlan_log("[PUWIFI] busy service %s (%s) count %u\n",
				    service->getName(), service->getMetaClass()->getClassName(),
				    service->getBusyState());
			}
		}
		iter->release();
	}
	pudding_log_pump();
	thread_terminate(current_thread());
}

bool
IONetworkStackUserClient::start(IOService *provider)
{
	if (!IOUserClient::start(provider)) {
		return false;
	}
	char name[32];
	proc_selfname(name, sizeof(name));
	wlan_log("[PUWIFI] IONetworkStack opened by %s, registry busy %u\n",
	    name, (unsigned)IOService::getServiceRoot()->getBusyState());
	int capture = 0;
	if (!PE_parse_boot_argn("pudding_wifi_dump", &capture, sizeof(capture))) {
		(void)PE_parse_boot_argn("nezha_wifi_dump", &capture, sizeof(capture));
	}
	thread_t thread;
	if (capture == 1 && kernel_thread_start(network_quiet_diagnostic, NULL, &thread) == KERN_SUCCESS) {
		thread_deallocate(thread);
	}
	return true;
}

IOReturn
IONetworkStackUserClient::clientClose(void)
{
	if (!isInactive()) {
		terminate();
	}
	return kIOReturnSuccess;
}

IOReturn
IONetworkStackUserClient::setProperties(OSObject *properties)
{
	static unsigned logged;
	if (logged++ < 8u) {
		char text[160] = "?";
		OSSerialize *s = OSSerialize::withCapacity(256);
		if (s) {
			if (properties && properties->serialize(s)) {
				strlcpy(text, s->text(), sizeof(text));
			}
			s->release();
		}
		wlan_log("[PUWIFI] IONetworkStack setProperties: %s\n", text);
	}
	return kIOReturnSuccess;
}

static int
network_stack_publish(void)
{
	IOService *resources = IOService::getResourceService();
	IONetworkStack *stack = new IONetworkStack;
	if (!resources || !stack || !stack->init()) {
		OSSafeReleaseNULL(stack);
		return ENOMEM;
	}
	stack->setName("IONetworkStack");
	stack->setProperty(kIOUserClientClassKey, "IONetworkStackUserClient");
	int error = EIO;
	if (stack->attach(resources)) {
		if (stack->start(resources)) {
			stack->registerService();
			error = 0;
		} else {
			stack->detach(resources);
		}
	}
	stack->release();
	return error;
}

extern "C" int peach_wlan_publish(const char *name, const unsigned char *mac);
extern "C" int
peach_wlan_publish(const char *name, const unsigned char *mac)
{
	int stack_error = network_stack_publish();
	if (stack_error) {
		return stack_error;
	}
	IOService *provider = IOService::getPlatform();
	IO80211Controller *controller = new IO80211Controller;
	IO80211Interface *interface = new IO80211Interface;
	OSData *address = OSData::withBytes(mac, 6);
	if (!provider || !controller || !interface || !address ||
	    !controller->init() || !interface->init()) {
		OSSafeReleaseNULL(controller);
		OSSafeReleaseNULL(interface);
		OSSafeReleaseNULL(address);
		return ENOMEM;
	}
	controller->setName("PuddingPeachWLAN");
	controller->setProperty("IOMACAddress", address);
	controller->setProperty("IOBuiltin", true);
	address->release();
	interface->setName("PuddingPeachInterface");
	interface->setProperty("IOInterfaceName", name);
	interface->setProperty("BSD Name", name);
	interface->setProperty("IOInterfaceNamePrefix", "en");
	interface->setProperty("IOInterfaceType", 6ULL, 32);
	interface->setProperty("IOInterfaceUnit", 0ULL, 32);
	interface->setProperty("IOBuiltin", true);
	interface->setProperty("IOPrimaryInterface", true);
	interface->setProperty("IO80211InterfaceRole", "Infrastructure");
	int error = EIO;
	if (controller->attach(provider)) {
		if (controller->start(provider)) {
			if (interface->attach(controller)) {
				if (interface->start(controller)) {
					controller->registerService();
					interface->registerService();
					wlan_log("[PUWIFI] IO80211Interface %s published (mac %02x:%02x:%02x:%02x:%02x:%02x)\n",
					    name, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
					pudding_log_pump();
					error = 0;
				} else {
					interface->detach(controller);
				}
			}
			if (error) {
				controller->stop(provider);
			}
		}
		if (error) {
			controller->detach(provider);
		}
	}
	interface->release();
	controller->release();
	return error;
}
