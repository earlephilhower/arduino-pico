// For FreeRTOS, we'll just use the NOSYS version because we already safely handle it
#ifdef __FREERTOS

#include "lwip/init.h"
#include "pico/async_context.h"

bool lwip_freertos_init(async_context_t *context) {
    (void) context;
    return true;
}

void lwip_freertos_deinit(__unused async_context_t *context) {
    (void) context;
    panic("unsupported");
}
#endif
