// The first attachInterrupt() registers the GPIO interrupt through the IPC task of the core, which has a
// stack of only 1 KB (fixed in the prebuilt ESP-IDF). The call needs nearly all of it: when another
// interrupt comes in at the wrong moment the stack overflows and the device restarts during start-up.
// A caller that is pinned to the wanted core can do the work itself, on its own stack.
#include <esp_ipc.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

extern "C" {
esp_err_t __real_esp_ipc_call_blocking(uint32_t core, esp_ipc_func_t func, void *arg);

esp_err_t __wrap_esp_ipc_call_blocking(uint32_t core, esp_ipc_func_t func, void *arg) {
    if (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING && !xPortInIsrContext() &&
        xTaskGetCoreID(nullptr) == (BaseType_t)core) {
        func(arg);
        return ESP_OK;
    }
    return __real_esp_ipc_call_blocking(core, func, arg);
}
}
