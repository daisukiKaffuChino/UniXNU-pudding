// SPDX-License-Identifier: BSD-2-Clause-Patent
// Pudding (Xiaomi 17, SM8850) 21H461 IOHIDDevice bridge for:
//   1. PuddingTouchHid   - 10-contact multitouch digitizer (Report ID 3, 0..32767)
//                          with FromEdgeTip (0x800) edge-swipe marking for Hello/Home bar.
//   2. PuddingButtonsHid - Consumer Control buttons (Report ID 2: Home/Power/Vol+/Vol-).
// Uses the unmodified prelinked 21H461 IOHIDFamily / IOHIDEventDriver ABI, verified at build time.
#include "OriginalHidDeviceABI.h"
#include "OriginalHidEventABI.h"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOCatalogue.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOWorkLoop.h>
#include <libkern/c++/OSArray.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSIterator.h>
#include <libkern/c++/OSKext.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSString.h>
#include <libkern/c++/OSSymbol.h>
#include <libkern/c++/OSUnserialize.h>
#include <mach/kmod.h>
#include <pexpert/pexpert.h>
#include <stdarg.h>

extern "C" {
extern kmod_info_t g_kernel_kmod_info;
extern task_t kernel_task;
extern kern_return_t OSKextLoadKextWithIdentifier(const char *);
extern kern_return_t kernel_thread_start(void (*)(void *, int), void *, thread_t *);
extern void thread_deallocate(thread_t);
extern kern_return_t thread_terminate(thread_t);
extern thread_t current_thread(void);
extern void pudding_fbcon_mark(const char *);
extern void pudding_keys_init(void);
extern void pudding_touch_init(void);
extern void pudding_cpu_init(void);
void pudding_hid_static_init(void) __asm__("__GLOBAL__sub_I_pudding_hid_input.cpp");
volatile uint32_t pudding_hid_stats[12];
volatile uint32_t pudding_edge_stats[8];
}

static void
puhidLog(const char *fmt, ...)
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

/* 36-bit physically contiguous DMA buffer for SM8850 apps_smmu GPI DMA (touch). */
extern "C" int
pudding_dma_alloc_36bit(uint32_t size, vm_offset_t *va_out, uint64_t *pa_out)
{
    if (!size || !va_out || !pa_out) {
        return -1;
    }
    IOBufferMemoryDescriptor *md = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task,
        static_cast<IOOptionBits>(kIODirectionInOut) | static_cast<IOOptionBits>(kIOMemoryPhysicallyContiguous),
        size, 0x0000000FFFFFF000ULL);
    if (!md) {
        return -2;
    }
    void *va = md->getBytesNoCopy();
    IOPhysicalAddress pa = md->getPhysicalAddress();
    if (!va || !pa || ((uint64_t)pa + size > (1ULL << 36))) {
        md->release();
        return -3;
    }
    bzero(va, size);
    /* Intentionally retained for the bounded boot lifetime of the GPI DMA ring. */
    *va_out = (vm_offset_t)(uintptr_t)va;
    *pa_out = (uint64_t)pa;
    return 0;
}

/* ---- Edge swipe policy (FromEdgeTip = 0x800, tuned to 1220x2656 panel) ---- */
namespace PuddingEdge {
enum : uint32_t { TouchChanged = 2, FromEdgeTip = 0x800 };
enum : int32_t { EdgeX = 48 * 65536 / 1220, EdgeY = 120 * 65536 / 2656 };

struct Tracker {
    bool edge[256];
    bool mark(uint32_t index, uint32_t mask, bool touch, int32_t x, int32_t y) {
        if (index >= 256 || x < 0 || y < 0 || x > 65536 || y > 65536) {
            return false;
        }
        if ((mask & TouchChanged) && touch) {
            edge[index] = (x < EdgeX || x > 65536 - EdgeX || y < EdgeY || y > 65536 - EdgeY);
        }
        bool result = edge[index];
        if (!touch && (mask & TouchChanged)) {
            edge[index] = false;
        }
        return result;
    }
};

static uintptr_t table[PuddingEventABI::DriverSlots];
static IORegistryEntry *installedDriver;
static uintptr_t originalDispatch;
static Tracker tracker;

static void count(unsigned n) {
    __atomic_fetch_add(&pudding_edge_stats[n], 1u, __ATOMIC_RELAXED);
}

template<typename R, typename... Args>
static R callSlot(void *object, unsigned slot, Args... args) {
    return reinterpret_cast<R (*)(void *, Args...)>(
        (*reinterpret_cast<uintptr_t **>(object))[slot])(object, args...);
}

static bool validEvent(OSObject *event) {
    return event && *reinterpret_cast<uintptr_t **>(event) ==
        reinterpret_cast<uintptr_t *>(PuddingEventABI::EventVptr);
}

static bool markEvent(OSObject *event) {
    if (!validEvent(event) || callSlot<uint32_t>(event, 18) != 11) {
        count(4);
        return false;
    }
    count(2);
    int32_t index = callSlot<int32_t, uint32_t, IOOptionBits>(event, 23, 0xb0005, 0);
    int32_t mask = callSlot<int32_t, uint32_t, IOOptionBits>(event, 23, 0xb0007, 0);
    bool down = callSlot<int32_t, uint32_t, IOOptionBits>(event, 23, 0xb0009, 0) != 0;
    int32_t x = callSlot<int32_t, uint32_t, IOOptionBits>(event, 25, 0xb0000, 0);
    int32_t y = callSlot<int32_t, uint32_t, IOOptionBits>(event, 25, 0xb0001, 0);
    if (tracker.mark(static_cast<uint32_t>(index), static_cast<uint32_t>(mask), down, x, y)) {
        callSlot<void, uint32_t, int32_t, IOOptionBits>(
            event, 24, 0xb0007, static_cast<int32_t>(static_cast<uint32_t>(mask) | FromEdgeTip), 0);
        count(3);
        return true;
    }
    return false;
}

static void dispatchHook(IOService *self, OSObject *event, IOOptionBits options) {
    count(1);
    if (validEvent(event) && callSlot<uint32_t>(event, 18) == 11) {
        OSArray *children = *reinterpret_cast<OSArray **>(reinterpret_cast<uint8_t *>(event) + 24);
        if (children && OSDynamicCast(OSArray, children) && children->getCount() <= 32) {
            bool any = false;
            for (unsigned i = 0; i < children->getCount(); ++i) {
                any |= markEvent(children->getObject(i));
            }
            if (any) {
                int32_t mask = callSlot<int32_t, uint32_t, IOOptionBits>(event, 23, 0xb0007, 0);
                callSlot<void, uint32_t, int32_t, IOOptionBits>(
                    event, 24, 0xb0007, static_cast<int32_t>(static_cast<uint32_t>(mask) | FromEdgeTip), 0);
            }
        } else if (!children) {
            markEvent(event);
        } else {
            count(4);
        }
    }
    reinterpret_cast<void (*)(IOService *, OSObject *, IOOptionBits)>(originalDispatch)(
        self, event, options);
}

static bool install(IORegistryEntry *driver) {
    if (installedDriver) {
        return true;
    }
    if (!driver) {
        return false;
    }
    uintptr_t *orig = *reinterpret_cast<uintptr_t **>(driver);
    const uintptr_t *expected = nullptr;
    unsigned size = 0, kind = 0;
    if (orig == reinterpret_cast<uintptr_t *>(PuddingEventABI::DriverVptr)) {
        expected = PuddingEventABI::DriverMethods;
        size = 0x108;
        kind = 1;
    } else if (orig == reinterpret_cast<uintptr_t *>(PuddingEventABI::UserDriverVptr)) {
        expected = PuddingEventABI::UserDriverMethods;
        size = 0x110;
        kind = 2;
    }
    pudding_edge_stats[6] = kind;
    pudding_edge_stats[7] = driver->getMetaClass()->getClassSize();
    if (!expected) {
        pudding_edge_stats[5] = 1;
        return false;
    }
    if (pudding_edge_stats[7] != size) {
        pudding_edge_stats[5] = 2;
        return false;
    }
    /* Slots 0..167 inherit native IOService methods relocated at prelink time; verify kext-local slots 168..219. */
    if (memcmp(orig + 168, expected + 168, (PuddingEventABI::DriverSlots - 168) * sizeof(uintptr_t)) != 0 ||
        orig[198] != expected[198]) {
        pudding_edge_stats[5] = 3;
        return false;
    }
    originalDispatch = orig[198];
    memcpy(table, orig, sizeof(table));
    table[198] = reinterpret_cast<uintptr_t>(&dispatchHook);
    driver->retain();
    installedDriver = driver;
    __asm__ volatile("dmb ish" ::: "memory");
    *reinterpret_cast<uintptr_t **>(driver) = table;
    pudding_edge_stats[0] = 1;
    return true;
}
}  // namespace PuddingEdge

/* ---- In-kernel IOHIDEventDriver personalities ---- */
static const char kTouchPersonality[] = R"plist(
<dict>
 <key>CFBundleIdentifier</key><string>com.apple.iokit.IOHIDFamily</string>
 <key>IOClass</key><string>IOHIDEventDriver</string>
 <key>IOProviderClass</key><string>IOHIDInterface</string>
 <key>IOProbeScore</key><integer>100000</integer>
 <key>IOMatchDefer</key><false/>
 <key>HIDDefaultBehavior</key><string></string>
 <key>Product</key><string>Pudding Synaptics Touchscreen</string>
 <key>Transport</key><string>SPI</string>
 <key>IOPropertyMatch</key><dict>
  <key>Product</key><string>Pudding Synaptics Touchscreen</string>
  <key>Transport</key><string>SPI</string>
 </dict>
 <key>DeviceUsagePairs</key><array><dict>
  <key>DeviceUsagePage</key><integer>13</integer>
  <key>DeviceUsage</key><integer>4</integer>
 </dict></array>
</dict>
)plist";

static const char kButtonsPersonality[] = R"plist(
<dict>
 <key>CFBundleIdentifier</key><string>com.apple.iokit.IOHIDFamily</string>
 <key>IOClass</key><string>IOHIDEventDriver</string>
 <key>IOProviderClass</key><string>IOHIDInterface</string>
 <key>IOProbeScore</key><integer>100000</integer>
 <key>IOMatchDefer</key><false/>
 <key>HIDDefaultBehavior</key><string></string>
 <key>Product</key><string>Pudding Hardware Buttons</string>
 <key>Transport</key><string>SPMI</string>
 <key>IOPropertyMatch</key><dict>
  <key>Product</key><string>Pudding Hardware Buttons</string>
  <key>Transport</key><string>SPMI</string>
 </dict>
 <key>DeviceUsagePairs</key><array><dict>
  <key>DeviceUsagePage</key><integer>12</integer>
  <key>DeviceUsage</key><integer>1</integer>
 </dict></array>
</dict>
)plist";

static bool
registerKernelPersonality(const char *xml)
{
    OSString *err = nullptr;
    OSObject *obj = OSUnserializeXML(xml, &err);
    OSDictionary *pers = OSDynamicCast(OSDictionary, obj);
    OSArray *drivers = OSArray::withCapacity(1);
    bool ok = pers && !err && drivers && drivers->setObject(pers) &&
        gIOCatalogue && gIOCatalogue->addDrivers(drivers, false);
    OSSafeReleaseNULL(drivers);
    OSSafeReleaseNULL(obj);
    OSSafeReleaseNULL(err);
    return ok;
}

static IORegistryEntry *
findEventDriver(IORegistryEntry *parent, unsigned depth)
{
    if (!depth || !parent) {
        return nullptr;
    }
    OSIterator *it = parent->getChildIterator(gIOServicePlane);
    if (!it) {
        return nullptr;
    }
    IORegistryEntry *found = nullptr;
    while (OSObject *child = it->getNextObject()) {
        IORegistryEntry *entry = OSDynamicCast(IORegistryEntry, child);
        if (!entry) {
            continue;
        }
        if (entry->metaCast("IOHIDEventDriver")) {
            entry->retain();
            found = entry;
            break;
        }
        found = findEventDriver(entry, depth - 1);
        if (found) {
            break;
        }
    }
    it->release();
    return found;
}

/* ---- Touch Digitizer HID (Report ID 3, 10 contacts, 0..32767) ---- */
#define PUDDING_FINGER_DESC \
  0x09,0x22,0xa1,0x02,0x09,0x42,0x15,0,0x25,1,0x75,1,0x95,1,0x81,2,0x09,0x47,0x81,2,0x75,6,0x95,1,0x81,3, \
  0x09,0x51,0x75,8,0x95,1,0x15,0,0x26,0xff,0,0x81,2, \
  0x05,1,0x09,0x30,0x15,0,0x26,0xff,0x7f,0x75,16,0x95,1,0x81,2,0x09,0x31,0x81,2,0x05,0x0d,0xc0,

static const uint8_t kTouchDescriptor[] = {
    0x05, 0x0d, 0x09, 0x04, 0xa1, 0x01, 0x85, 0x03,
    PUDDING_FINGER_DESC PUDDING_FINGER_DESC PUDDING_FINGER_DESC PUDDING_FINGER_DESC PUDDING_FINGER_DESC
    PUDDING_FINGER_DESC PUDDING_FINGER_DESC PUDDING_FINGER_DESC PUDDING_FINGER_DESC PUDDING_FINGER_DESC
    0x09, 0x54, 0x75, 0x08, 0x95, 0x01, 0x15, 0x00, 0x26, 0xff, 0x00, 0x81, 0x02, 0xc0,
};

struct TouchPoint {
    uint16_t x;
    uint16_t y;
    uint8_t id;
};

struct TouchFrame {
    unsigned count;
    TouchPoint points[10];
};

class PuddingTouchHid : public IOHIDDevice {
    OSDeclareDefaultStructors(PuddingTouchHid)
    IOWorkLoop *loop = nullptr;
    TouchFrame previous = {};
    bool eventDriverReady = false;
    bool propsPublished = false;

    IOReturn writeReport(const TouchFrame &current, const TouchFrame &up) {
        if (current.count + up.count > 10) {
            return kIOReturnBadArgument;
        }
        uint8_t report[62] = {3};
        unsigned index = 0;
        for (unsigned group = 0; group < 2; ++group) {
            const TouchFrame &frame = group ? up : current;
            for (unsigned i = 0; i < frame.count; ++i, ++index) {
                const TouchPoint &pt = frame.points[i];
                uint8_t *f = report + 1 + index * 6;
                f[0] = group ? 2u : 3u;
                f[1] = pt.id;
                f[2] = static_cast<uint8_t>(pt.x & 0xffu);
                f[3] = static_cast<uint8_t>((pt.x >> 8) & 0xffu);
                f[4] = static_cast<uint8_t>(pt.y & 0xffu);
                f[5] = static_cast<uint8_t>((pt.y >> 8) & 0xffu);
            }
        }
        report[61] = static_cast<uint8_t>(index);
        IOBufferMemoryDescriptor *mem = IOBufferMemoryDescriptor::withBytes(
            report, sizeof(report), kIODirectionNone);
        IOReturn rc = mem ? IOHIDDevice::handleReport(mem, 0, 0) : kIOReturnNoMemory;
        OSSafeReleaseNULL(mem);
        __atomic_fetch_add(&pudding_hid_stats[2], 1u, __ATOMIC_RELAXED);
        pudding_hid_stats[3] = static_cast<uint32_t>(rc);
        if (rc) {
            __atomic_fetch_add(&pudding_hid_stats[4], 1u, __ATOMIC_RELAXED);
        }
        return rc;
    }

    bool bindDriverLocked() {
        if (eventDriverReady && propsPublished) {
            return true;
        }
        IORegistryEntry *driver = findEventDriver(this, 4);
        if (!driver) {
            return false;
        }
        eventDriverReady = true;
        if (!propsPublished) {
            propsPublished = true;
            driver->setProperty("Built-In", kOSBooleanTrue);
            driver->setProperty("DisplayIntegrated", kOSBooleanTrue);
            driver->setProperty("PrimaryUsagePage", (unsigned long long)0x0d, 32);
            driver->setProperty("PrimaryUsage", (unsigned long long)4, 32);
            if (IORegistryEntry *iface = driver->getParentEntry(gIOServicePlane)) {
                iface->setProperty("Built-In", kOSBooleanTrue);
                iface->setProperty("DisplayIntegrated", kOSBooleanTrue);
                iface->setProperty("PrimaryUsagePage", (unsigned long long)0x0d, 32);
                iface->setProperty("PrimaryUsage", (unsigned long long)4, 32);
            }
            (void)PuddingEdge::install(driver);
        }
        OSSafeReleaseNULL(driver);
        pudding_hid_stats[1] = 1u;
        return true;
    }

    static IOReturn sendAction(OSObject *owner, void *data, void *, void *, void *) {
        PuddingTouchHid *self = OSDynamicCast(PuddingTouchHid, owner);
        const TouchFrame *frame = static_cast<const TouchFrame *>(data);
        if (!self || !frame || frame->count > 10) {
            return kIOReturnBadArgument;
        }
        if (!self->bindDriverLocked()) {
            return kIOReturnNotReady;
        }
        TouchFrame up = {};
        for (unsigned i = 0; i < self->previous.count; ++i) {
            const TouchPoint &p = self->previous.points[i];
            bool found = false;
            for (unsigned j = 0; j < frame->count; ++j) {
                if (frame->points[j].id == p.id) {
                    found = true;
                    break;
                }
            }
            if (!found && up.count < 10) {
                up.points[up.count++] = p;
            }
        }
        IOReturn rc = kIOReturnSuccess;
        if (frame->count + up.count > 10) {
            TouchFrame empty = {};
            rc = self->writeReport(empty, self->previous);
            if (rc) {
                return rc;
            }
            self->previous = {};
            up = {};
        }
        if (frame->count || up.count) {
            rc = self->writeReport(*frame, up);
        }
        if (!rc) {
            self->previous = *frame;
        }
        return rc;
    }

    static IOReturn bindAction(OSObject *owner, void *, void *, void *, void *) {
        PuddingTouchHid *self = OSDynamicCast(PuddingTouchHid, owner);
        return (self && self->bindDriverLocked()) ? kIOReturnSuccess : kIOReturnNotReady;
    }

public:
    IOWorkLoop *getWorkLoop() const override { return loop; }
    OSString *newTransportString() const override { return OSString::withCString("SPI"); }
    OSString *newProductString() const override { return OSString::withCString("Pudding Synaptics Touchscreen"); }
    IOReturn newReportDescriptor(IOMemoryDescriptor **out) const override {
        if (!out) {
            return kIOReturnBadArgument;
        }
        *out = IOBufferMemoryDescriptor::withBytes(kTouchDescriptor, sizeof(kTouchDescriptor), kIODirectionNone);
        return *out ? kIOReturnSuccess : kIOReturnNoMemory;
    }
    bool start(IOService *provider) override {
        loop = IOWorkLoop::workLoop();
        if (!loop) {
            return false;
        }
        if (!setProperty("HIDDefaultBehavior", true) ||
            !setProperty("Built-In", true) ||
            !setProperty("DisplayIntegrated", true) ||
            !setProperty("DigitizerCollectionDispatch", true)) {
            return false;
        }
        if (!registerKernelPersonality(kTouchPersonality)) {
            return false;
        }
        return IOHIDDevice::start(provider);
    }
    void stop(IOService *provider) override { IOHIDDevice::stop(provider); }
    void free() override { OSSafeReleaseNULL(loop); IOHIDDevice::free(); }
    IOReturn send(const TouchFrame &frame) {
        return loop ? loop->runAction(&PuddingTouchHid::sendAction, this,
            const_cast<TouchFrame *>(&frame)) : kIOReturnNotReady;
    }
    bool pollBind() {
        return loop && loop->runAction(&PuddingTouchHid::bindAction, this) == kIOReturnSuccess;
    }
};
OSDefineMetaClassAndStructors(PuddingTouchHid, IOHIDDevice)

/* ---- Hardware Buttons HID (Report ID 2: bit0=Menu/Home, bit1=Power, bit2=Vol+, bit3=Vol-) ---- */
static const uint8_t kButtonsDescriptor[] = {
    0x05, 0x0c,       /* Usage Page (Consumer) */
    0x09, 0x01,       /* Usage (Consumer Control) */
    0xa1, 0x01,       /* Collection (Application) */
    0x85, 0x02,       /*   Report ID (2) */
    0x15, 0x00,       /*   Logical Minimum (0) */
    0x25, 0x01,       /*   Logical Maximum (1) */
    0x75, 0x01,       /*   Report Size (1) */
    0x95, 0x04,       /*   Report Count (4) */
    0x09, 0x40,       /*   Usage (Menu / Home) */
    0x09, 0x30,       /*   Usage (Power) */
    0x09, 0xe9,       /*   Usage (Volume Increment) */
    0x09, 0xea,       /*   Usage (Volume Decrement) */
    0x81, 0x02,       /*   Input (Data, Var, Abs) */
    0x75, 0x04,       /*   Report Size (4) */
    0x95, 0x01,       /*   Report Count (1) */
    0x81, 0x03,       /*   Input (Const, Var, Abs) */
    0xc0,             /* End Collection */
};

class PuddingButtonsHid : public IOHIDDevice {
    OSDeclareDefaultStructors(PuddingButtonsHid)
    IOWorkLoop *loop = nullptr;
    bool eventDriverReady = false;

    bool bindDriverLocked() {
        if (eventDriverReady) {
            return true;
        }
        IORegistryEntry *driver = findEventDriver(this, 4);
        if (!driver) {
            return false;
        }
        eventDriverReady = true;
        driver->setProperty("Built-In", kOSBooleanTrue);
        if (IORegistryEntry *iface = driver->getParentEntry(gIOServicePlane)) {
            iface->setProperty("Built-In", kOSBooleanTrue);
        }
        OSSafeReleaseNULL(driver);
        pudding_hid_stats[6] = 1u;
        return true;
    }

    static IOReturn sendAction(OSObject *owner, void *data, void *, void *, void *) {
        PuddingButtonsHid *self = OSDynamicCast(PuddingButtonsHid, owner);
        if (!self) {
            return kIOReturnBadArgument;
        }
        if (!self->bindDriverLocked()) {
            return kIOReturnNotReady;
        }
        uint32_t mask = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(data));
        uint8_t report[2] = { 2u, static_cast<uint8_t>(mask & 0x0fu) };
        IOBufferMemoryDescriptor *mem = IOBufferMemoryDescriptor::withBytes(
            report, sizeof(report), kIODirectionNone);
        IOReturn rc = mem ? self->IOHIDDevice::handleReport(mem, 0, 0) : kIOReturnNoMemory;
        OSSafeReleaseNULL(mem);
        __atomic_fetch_add(&pudding_hid_stats[7], 1u, __ATOMIC_RELAXED);
        pudding_hid_stats[8] = static_cast<uint32_t>(rc);
        return rc;
    }

    static IOReturn bindAction(OSObject *owner, void *, void *, void *, void *) {
        PuddingButtonsHid *self = OSDynamicCast(PuddingButtonsHid, owner);
        return (self && self->bindDriverLocked()) ? kIOReturnSuccess : kIOReturnNotReady;
    }

public:
    IOWorkLoop *getWorkLoop() const override { return loop; }
    OSString *newTransportString() const override { return OSString::withCString("SPMI"); }
    OSString *newProductString() const override { return OSString::withCString("Pudding Hardware Buttons"); }
    IOReturn newReportDescriptor(IOMemoryDescriptor **out) const override {
        if (!out) {
            return kIOReturnBadArgument;
        }
        *out = IOBufferMemoryDescriptor::withBytes(kButtonsDescriptor, sizeof(kButtonsDescriptor), kIODirectionNone);
        return *out ? kIOReturnSuccess : kIOReturnNoMemory;
    }
    bool start(IOService *provider) override {
        loop = IOWorkLoop::workLoop();
        if (!loop) {
            return false;
        }
        if (!setProperty("HIDDefaultBehavior", true) ||
            !setProperty("Built-In", true)) {
            return false;
        }
        if (!registerKernelPersonality(kButtonsPersonality)) {
            return false;
        }
        return IOHIDDevice::start(provider);
    }
    void stop(IOService *provider) override { IOHIDDevice::stop(provider); }
    void free() override { OSSafeReleaseNULL(loop); IOHIDDevice::free(); }
    IOReturn send(uint32_t mask) {
        return loop ? loop->runAction(&PuddingButtonsHid::sendAction, this,
            reinterpret_cast<void *>(static_cast<uintptr_t>(mask))) : kIOReturnNotReady;
    }
    bool pollBind() {
        return loop && loop->runAction(&PuddingButtonsHid::bindAction, this) == kIOReturnSuccess;
    }
};
OSDefineMetaClassAndStructors(PuddingButtonsHid, IOHIDDevice)

static PuddingTouchHid *gTouchHid;
static PuddingButtonsHid *gButtonsHid;
static volatile int gInputStarted;

extern "C" int
pudding_hid_send_touch_frame(uint32_t mask, const int *px, const int *py, int max_w, int max_h)
{
    PuddingTouchHid *dev = __atomic_load_n(&gTouchHid, __ATOMIC_ACQUIRE);
    if (!dev || max_w <= 1 || max_h <= 1) {
        return int(kIOReturnNotReady);
    }
    TouchFrame frame = {};
    if (mask && px && py) {
        for (unsigned id = 0; id < 10; ++id) {
            if (!(mask & (1u << id))) {
                continue;
            }
            int x = px[id];
            int y = py[id];
            if (x < 0) x = 0;
            if (y < 0) y = 0;
            if (x >= max_w) x = max_w - 1;
            if (y >= max_h) y = max_h - 1;
            unsigned at = frame.count++;
            frame.points[at].id = static_cast<uint8_t>(id);
            frame.points[at].x = static_cast<uint16_t>((static_cast<uint64_t>(x) * 32767ULL) / static_cast<uint64_t>(max_w - 1));
            frame.points[at].y = static_cast<uint16_t>((static_cast<uint64_t>(y) * 32767ULL) / static_cast<uint64_t>(max_h - 1));
        }
    }
    return int(dev->send(frame));
}

extern "C" int
pudding_hid_send_buttons(uint32_t mask)
{
    PuddingButtonsHid *dev = __atomic_load_n(&gButtonsHid, __ATOMIC_ACQUIRE);
    if (!dev) {
        return int(kIOReturnNotReady);
    }
    return int(dev->send(mask));
}

static void
puddingInputBootstrap(void *, int)
{
    pudding_hid_stats[0] = 1u;
    kern_return_t famRc = OSKextLoadKextWithIdentifier("com.apple.iokit.IOHIDFamily");
    kern_return_t drvRc = famRc ? famRc : OSKext::loadKextWithIdentifier(
        "com.apple.iokit.IOHIDEventDriver", true, false,
        kOSKextExcludeNone, kOSKextExcludeNone, nullptr);
    puhidLog("[PUHID] kext load fam=0x%x drv=0x%x\n", (unsigned)famRc, (unsigned)drvRc);
    if (famRc) {
        pudding_hid_stats[0] = 0x101u;
        goto done;
    }

    {
        const OSSymbol *sym = OSSymbol::withCString("IOHIDDevice");
        const OSMetaClass *meta = sym ? OSMetaClass::getMetaClassWithName(sym) : nullptr;
        OSSafeReleaseNULL(sym);
        if (!meta || meta != &IOHIDDevice::gMetaClass || meta->getClassSize() != 0xd0) {
            puhidLog("[PUHID] IOHIDDevice metaclass mismatch\n");
            pudding_hid_stats[0] = 0x102u;
            goto done;
        }
    }

    {
        void *handle = OSMetaClass::preModLoad(g_kernel_kmod_info.name);
        if (!handle) {
            puhidLog("[PUHID] preModLoad failed\n");
            pudding_hid_stats[0] = 0x103u;
            goto done;
        }
        pudding_hid_static_init();
        kern_return_t metaRc = OSMetaClass::postModLoad(handle);
        if (metaRc) {
            puhidLog("[PUHID] postModLoad rc=0x%x\n", (unsigned)metaRc);
            pudding_hid_stats[0] = 0x104u;
            goto done;
        }
    }

    {
        OSDictionary *match = IOService::serviceMatching("IOHIDResource");
        IOService *resource = match ? IOService::waitForMatchingService(match, 15000000000ULL) : nullptr;
        OSSafeReleaseNULL(match);
        if (!resource) {
            puhidLog("[PUHID] IOHIDResource timeout\n");
            pudding_hid_stats[0] = 0x105u;
            goto done;
        }

        PuddingTouchHid *touch = new PuddingTouchHid;
        bool tAtt = false, tStart = false;
        if (touch && touch->init()) {
            tAtt = touch->attach(resource);
            if (tAtt) {
                tStart = touch->start(resource);
            }
        }
        if (tStart) {
            touch->setName("PuddingSynapticsTouch");
            touch->registerService();
            __atomic_store_n(&gTouchHid, touch, __ATOMIC_RELEASE);
        } else {
            if (tAtt) touch->detach(resource);
            OSSafeReleaseNULL(touch);
        }

        PuddingButtonsHid *buttons = new PuddingButtonsHid;
        bool bAtt = false, bStart = false;
        if (buttons && buttons->init()) {
            bAtt = buttons->attach(resource);
            if (bAtt) {
                bStart = buttons->start(resource);
            }
        }
        if (bStart) {
            buttons->setName("PuddingHardwareButtons");
            buttons->registerService();
            __atomic_store_n(&gButtonsHid, buttons, __ATOMIC_RELEASE);
        } else {
            if (bAtt) buttons->detach(resource);
            OSSafeReleaseNULL(buttons);
        }
        OSSafeReleaseNULL(resource);
        pudding_hid_stats[0] = (tStart ? 0x10u : 0u) | (bStart ? 0x20u : 0u);
        puhidLog("[PUHID] ready touch=%u buttons=%u\n", tStart ? 1u : 0u, bStart ? 1u : 0u);

        /* Start SM8850 hardware drivers now that HID services are registered. */
        pudding_keys_init();
        pudding_touch_init();
        pudding_cpu_init();

        /* Proactively bind IOHIDEventDriver properties + edge hook before first touch. */
        bool tBound = false, bBound = false;
        for (unsigned tries = 0; tries < 20 && !(tBound && bBound); ++tries) {
            IOSleep(500);
            if (!tBound && gTouchHid) {
                tBound = gTouchHid->pollBind();
            }
            if (!bBound && gButtonsHid) {
                bBound = gButtonsHid->pollBind();
            }
        }
        puhidLog("[PUHID] bound touch_ed=%u edges=%u(k=%u,e=%u) btn_ed=%u\n",
            tBound ? 1u : 0u, pudding_edge_stats[0], pudding_edge_stats[6],
            pudding_edge_stats[5], bBound ? 1u : 0u);
    }

done:
    (void)thread_terminate(current_thread());
}

extern "C" void
pudding_input_probe(void)
{
    unsigned enabled = 0;
    if (!PE_parse_boot_argn("pudding_input", &enabled, sizeof(enabled)) || enabled != 1u) {
        return;
    }
    if (__atomic_exchange_n(&gInputStarted, 1, __ATOMIC_ACQ_REL) != 0) {
        return;
    }
    thread_t thread = nullptr;
    if (kernel_thread_start(puddingInputBootstrap, nullptr, &thread) == KERN_SUCCESS) {
        thread_deallocate(thread);
    } else {
        puhidLog("[PUHID] thread start failed\n");
    }
}
