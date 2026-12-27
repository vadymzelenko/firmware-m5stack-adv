#ifndef POCKET_HOST
#include "plat.h"
#include "core/display.h"
#include "core/sd_functions.h"
#include "core/settings.h"
#include "core/utils.h"
#include "core/wifi/webInterface.h"
#include "core/wifi/wifi_common.h"
#include "modules/ble/ble_common.h"
#include "modules/others/audio.h"
#include <Preferences.h>
#include <esp_random.h>
#include <globals.h>

namespace plat {

const char *SD_ROOT = "/sd";
static const char *NVS_SPACE = "pocket";

bool sdReady() { return setupSdCard(); }
void idle() { vTaskDelay(1); }
uint32_t freeHeap() { return heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); }
uint32_t random32() { return esp_random(); }
int batteryPercent() {
    int b = getBattery();
    return b > 0 && b <= 100 ? b : -1;
}

bool loadBlob(const char *key, void *data, size_t size) {
    Preferences p;
    if (!p.begin(NVS_SPACE, true)) return false;
    bool ok = p.getBytesLength(key) == size && p.getBytes(key, data, size) == size;
    p.end();
    return ok;
}
void saveBlob(const char *key, const void *data, size_t size) {
    Preferences p;
    if (!p.begin(NVS_SPACE, false)) return;
    p.putBytes(key, data, size);
    p.end();
}
std::string loadString(const char *key) {
    Preferences p;
    if (!p.begin(NVS_SPACE, true)) return "";
    String s = p.isKey(key) ? p.getString(key, "") : String("");
    p.end();
    return s.c_str();
}
void saveString(const char *key, const std::string &value) {
    Preferences p;
    if (!p.begin(NVS_SPACE, false)) return;
    p.putString(key, value.c_str());
    p.end();
}

void screen(bool on) {
    if (on) {
        panelSleep(false);
        getBrightness();
    } else {
        turnOffDisplay();
        panelSleep(true);
    }
}
void keepAwake() { previousMillis = millis(); }

void freeForAudio() {
    uint32_t before = freeHeap();
    if (isAudioPlaying()) stopAudioPlayback();
    cleanlyStopWebUiForWiFiFeature();
    if (WiFi.getMode() != WIFI_MODE_NULL || wifiConnected) wifiDisconnect();
    stopBLEStack();
    Serial.printf("Player: free heap %u -> %u\n", (unsigned)before, (unsigned)freeHeap());
}

} // namespace plat
#endif
