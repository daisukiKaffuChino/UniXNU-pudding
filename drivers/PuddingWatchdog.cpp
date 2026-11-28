#include <IOKit/IOKitKeys.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOService.h>
#include <IOKit/IOUserClient.h>
#include <kern/task.h>
#include <libkern/c++/OSNumber.h>

struct WatchdogSelectorShape {
    uint32_t scalarInputCount;
    uint32_t structureInputSize;
    uint32_t scalarOutputCount;
    uint32_t structureOutputSize;
};

static const WatchdogSelectorShape kWatchdogSelectorShapes[] = {
    {0, 0, 1, 0}, {0, 0, 0, 0}, {0, 0x800, 0, 0}, {0, 0, 0, 0},
    {0, 0, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 0}, {1, 0, 0, 0},
    {0, 0, 0, 0}, {0, 0, 0, 2},
};

class PuddingWatchdog;

class PuddingWatchdogUserClient : public IOUserClient {
    OSDeclareDefaultStructors(PuddingWatchdogUserClient);

public:
    IOReturn clientClose(void) APPLE_KEXT_OVERRIDE;
    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *arguments,
        IOExternalMethodDispatch *dispatch, OSObject *target, void *reference) APPLE_KEXT_OVERRIDE;
};

class PuddingWatchdog : public IOService {
    OSDeclareDefaultStructors(PuddingWatchdog);

public:
    bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
    IOReturn setProperties(OSObject *properties) APPLE_KEXT_OVERRIDE;
    IOReturn newUserClient(task_t task, void *security, UInt32 type,
        OSDictionary *properties, IOUserClient **handler) APPLE_KEXT_OVERRIDE;
    IOReturn newUserClient(task_t task, void *security, UInt32 type,
        IOUserClient **handler) APPLE_KEXT_OVERRIDE;
};

OSDefineMetaClassAndStructors(PuddingWatchdogUserClient, IOUserClient);
OSDefineMetaClassAndStructors(PuddingWatchdog, IOService);

static bool
watchdogCallerAuthorized(task_t caller)
{
    if (!caller || caller != current_task() ||
        IOUserClient::clientHasPrivilege(caller, kIOClientPrivilegeAdministrator) != kIOReturnSuccess) {
        return false;
    }
    OSObject *entitlement = IOUserClient::copyClientEntitlement(
        caller, "com.apple.private.iowatchdog.user-access");
    const bool authorized = entitlement == kOSBooleanTrue;
    if (entitlement) {
        entitlement->release();
    }
    return authorized;
}

IOReturn
PuddingWatchdogUserClient::clientClose(void)
{
    terminate();
    return kIOReturnSuccess;
}

IOReturn
PuddingWatchdogUserClient::externalMethod(uint32_t selector,
    IOExternalMethodArguments *arguments, __unused IOExternalMethodDispatch *dispatch,
    __unused OSObject *target, __unused void *reference)
{
    if (!arguments) {
        return kIOReturnBadArgument;
    }
    if (selector >= sizeof(kWatchdogSelectorShapes) / sizeof(kWatchdogSelectorShapes[0])) {
        return kIOReturnUnsupported;
    }
    const WatchdogSelectorShape &shape = kWatchdogSelectorShapes[selector];
    const IOByteCount structureInputSize = arguments->structureInputDescriptor
        ? arguments->structureInputDescriptor->getLength() : arguments->structureInputSize;
    const IOByteCount structureOutputSize = arguments->structureOutputDescriptor
        ? arguments->structureOutputDescriptor->getLength() : arguments->structureOutputSize;
    if (arguments->scalarInputCount != shape.scalarInputCount ||
        arguments->scalarOutputCount != shape.scalarOutputCount ||
        structureInputSize != shape.structureInputSize ||
        structureOutputSize != shape.structureOutputSize ||
        (arguments->scalarInputCount && !arguments->scalarInput) ||
        (arguments->scalarOutputCount && !arguments->scalarOutput) ||
        (shape.structureInputSize && !arguments->structureInputDescriptor &&
            !arguments->structureInput) ||
        (shape.structureOutputSize && !arguments->structureOutputDescriptor &&
            !arguments->structureOutput) ||
        (arguments->structureOutputDescriptor &&
            arguments->structureOutputDescriptorSize != shape.structureOutputSize)) {
        return kIOReturnBadArgument;
    }
    if (selector == 0) {
        arguments->scalarOutput[0] = 0;
        return kIOReturnSuccess;
    }
    for (uint32_t index = 0; index < arguments->scalarOutputCount; ++index) {
        arguments->scalarOutput[index] = 0;
    }
    if (shape.structureOutputSize) {
        const uint8_t zeroOutput[2] = {0, 0};
        if (arguments->structureOutputDescriptor) {
            IOReturn result = arguments->structureOutputDescriptor->prepare(kIODirectionIn);
            if (result != kIOReturnSuccess) {
                return result;
            }
            const IOByteCount written = arguments->structureOutputDescriptor->writeBytes(
                0, zeroOutput, shape.structureOutputSize);
            const IOReturn completeResult = arguments->structureOutputDescriptor->complete(kIODirectionIn);
            if (written != shape.structureOutputSize) {
                return kIOReturnUnderrun;
            }
            if (completeResult != kIOReturnSuccess) {
                return completeResult;
            }
        } else {
            uint8_t *output = static_cast<uint8_t *>(arguments->structureOutput);
            for (uint32_t index = 0; index < shape.structureOutputSize; ++index) {
                output[index] = 0;
            }
        }
    }
    return kIOReturnSuccess;
}

bool
PuddingWatchdog::start(IOService *provider)
{
    if (!IOService::start(provider)) {
        return false;
    }
    if (!setProperty(kIOUserClientClassKey, "PuddingWatchdogUserClient") ||
        !setProperty("NativeSandboxGrantProcess", "watchdogd") ||
        !setProperty("PuddingWatchdogCompatibility", true) ||
        !setProperty("HardwareWatchdogAvailable", false) ||
        !setProperty("HardwarePMUAvailable", false) ||
        !setProperty("UserspaceMonitoringEnabled", false) ||
        !setProperty("IOPMUPrimary", 1ULL, 32)) {
        IOService::stop(provider);
        return false;
    }
    registerService();
    return true;
}

IOReturn
PuddingWatchdog::setProperties(OSObject *properties)
{
    if (!watchdogCallerAuthorized(current_task())) {
        return kIOReturnNotPrivileged;
    }
    OSDictionary *dictionary = OSDynamicCast(OSDictionary, properties);
    OSNumber *stage = dictionary
        ? OSDynamicCast(OSNumber, dictionary->getObject("IOPMUBootStage")) : nullptr;
    if (!stage) {
        return kIOReturnBadArgument;
    }
    return setProperty("IOPMUBootStage", stage) ? kIOReturnSuccess : kIOReturnNoMemory;
}

IOReturn
PuddingWatchdog::newUserClient(task_t task, void *security, UInt32 type,
    OSDictionary *properties, IOUserClient **handler)
{
    if (!handler) {
        return kIOReturnBadArgument;
    }
    *handler = nullptr;
    if (type != 1) {
        return kIOReturnUnsupported;
    }
    if (!watchdogCallerAuthorized(task)) {
        return kIOReturnNotPrivileged;
    }
    PuddingWatchdogUserClient *client = new PuddingWatchdogUserClient;
    if (!client) {
        return kIOReturnNoMemory;
    }
    if (!client->initWithTask(task, security, type, properties) || !client->attach(this)) {
        client->release();
        return kIOReturnError;
    }
    if (!client->start(this)) {
        client->detach(this);
        client->release();
        return kIOReturnError;
    }
    *handler = client;
    return kIOReturnSuccess;
}

IOReturn
PuddingWatchdog::newUserClient(task_t task, void *security, UInt32 type,
    IOUserClient **handler)
{
    return newUserClient(task, security, type, nullptr, handler);
}
