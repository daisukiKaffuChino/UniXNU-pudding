#include <IOKit/IOLib.h>
#include <pexpert/pexpert.h>
#include <stdint.h>
#include <string.h>

extern "C" {
static volatile uint32_t refusedOpens;
static volatile uint32_t openedClients;
static volatile uint32_t observedSelectors[6];

bool native_aks_state_enabled(void) {
    uint32_t enabled = 0;
    uint32_t events = 0;
    uint32_t sep = 0;
    bool aks_on = (PE_parse_boot_argn("aks", &enabled, sizeof(enabled)) && enabled == 1) ||
                  (PE_parse_boot_argn("sheng-aks", &enabled, sizeof(enabled)) && enabled == 1);
    return aks_on &&
        PE_parse_boot_argn("offline-key-events", &events, sizeof(events)) && events == 1 &&
        !(PE_parse_boot_argn("offline-keystore", &sep, sizeof(sep)) && sep == 1);
}

uint32_t native_aks_lock_state(void) {
    uint32_t state = 0;
    if (PE_parse_boot_argn("aks-sls", &state, sizeof(state)) && state <= 7) return state;
    if (PE_parse_boot_argn("sheng-aks-sls", &state, sizeof(state)) && state <= 7) return state;
    return 0;
}

size_t native_aks_device_id(uint8_t *out, size_t capacity) {
    static const uint8_t id[16] = {
        'P', 'U', 'D', 'D', 'I', 'N', 'G', '-',
        'S', 'M', '8', '8', '5', '0', '2', '1'
    };
    if (!out || capacity < sizeof(id)) return 0;
    memcpy(out, id, sizeof(id));
    return sizeof(id);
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
    if (selector >= 192) return;
    uint32_t mask = 1U << (selector & 31);
    uint32_t previous = __atomic_fetch_or(&observedSelectors[selector >> 5], mask, __ATOMIC_RELAXED);
    if (!(previous & mask)) IOLog("[PUAKS] selector=%u result=0x%x\n", selector, (uint32_t)result);
}
}
