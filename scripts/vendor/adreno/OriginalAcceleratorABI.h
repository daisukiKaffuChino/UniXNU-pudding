// SPDX-License-Identifier: MIT
#pragma once
// Exact iPadOS 17.7.11 (21H461) IOAcceleratorES base ABI, qualified against
// the target prelinked IOGPUFamily. This is only a declaration of the original
// class; it does not define, replace, or implement the Apple base class.
#include <IOKit/IOService.h>
class IOAcceleratorES : public IOService {
	OSDeclareAbstractStructors(IOAcceleratorES)
};
static_assert(sizeof(IOService) == 136 && sizeof(IOAcceleratorES) == 136,
    "21H461 IOAcceleratorES base extent");
