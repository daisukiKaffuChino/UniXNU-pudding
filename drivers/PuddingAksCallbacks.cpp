#include <IOKit/IOLib.h>
#include <pexpert/pexpert.h>
#include <stdint.h>

extern "C" {
static volatile uint32_t refusedOpens;
static volatile uint32_t openedClients;
static volatile uint32_t observedSelectors[4];

bool native_aks_state_enabled(void) {
    uint32_t enabled = 0;
    uint32_t events = 0;
    uint32_t sep = 0;
    return PE_parse_boot_argn("sheng-aks", &enabled, sizeof(enabled)) && enabled == 1 &&
        PE_parse_boot_argn("offline-key-events", &events, sizeof(events)) && events == 1 &&
        !(PE_parse_boot_argn("offline-keystore", &sep, sizeof(sep)) && sep == 1);
}

uint32_t native_aks_lock_state(void) {
    uint32_t state = 0;
    if (!PE_parse_boot_argn("sheng-aks-sls", &state, sizeof(state)) || state > 7) return 0;
    return state;
}

void native_keyevents_open_refused(void) {
    if (__atomic_fetch_add(&refusedOpens, 1, __ATOMIC_RELAXED) == 0)
        IOLog("[PUAKS] offline state client disabled; SEP remains unloaded\n");
}

void native_aks_opened(void) {
    __atomic_fetch_add(&openedClients, 1, __ATOMIC_RELAXED);
    IOLog("[PUAKS] offline state client opened; HardwareSEPAvailable=0\n");
}

void native_aks_call(uint32_t selector, int32_t result) {
    if (selector >= 128) return;
    uint32_t mask = 1U << (selector & 31);
    uint32_t previous = __atomic_fetch_or(&observedSelectors[selector >> 5], mask, __ATOMIC_RELAXED);
    if (!(previous & mask)) IOLog("[PUAKS] selector=%u result=0x%x\n", selector, (uint32_t)result);
}
}
