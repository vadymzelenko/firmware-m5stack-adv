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

bool charging() { return isCharging(); }
std::string clockText() {
    if (!clock_set) return "";
    struct tm now = rtc.getTimeStruct();
    char b[8];
    int h = bruceConfig.clock24hr ? now.tm_hour : (now.tm_hour + 11) % 12 + 1;
    snprintf(b, sizeof(b), "%d:%02d", h, now.tm_min);
    return b;
}
bool sdPresent() { return sdcardMounted; }
bool wifiOn() { return WiFi.getMode() != WIFI_MODE_NULL; }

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

// What the player takes (decoder 29 KB, sound buffers 16, stacks 14, file and index 6) plus some air
constexpr uint32_t PLAYER_NEEDS = 80000, PLAYER_BLOCK = 24000;

bool room(uint32_t bytes, uint32_t block) {
    return freeHeap() >= bytes && heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) >= block;
}
bool roomForAudio() { return room(PLAYER_NEEDS, PLAYER_BLOCK); }
void dropIdleWifi() {
    if (WiFi.getMode() != WIFI_MODE_STA || WiFi.isConnected() || wifiConnected) return;
    wifiDisconnect();
}

void freeForAudio() {
    uint32_t before = freeHeap();
    if (isAudioPlaying()) stopAudioPlayback();
    dropIdleWifi();
    if (roomForAudio()) return; // a connection stays up
    cleanlyStopWebUiForWiFiFeature();
    if (WiFi.getMode() != WIFI_MODE_NULL || wifiConnected) wifiDisconnect();
    stopBLEStack();
    Serial.printf("Player: free heap %u -> %u\n", (unsigned)before, (unsigned)freeHeap());
}


static volatile bool serviceStop = false;
static SemaphoreHandle_t serviceDone = nullptr;
void startService(void (*fn)()) {
    if (!serviceDone) serviceDone = xSemaphoreCreateBinary();
    serviceStop = false;
    // Reads the playlist from the card and writes the NVS, both need a few KB of stack
    BaseType_t ok = xTaskCreatePinnedToCore(
        [](void *p) {
            while (!serviceStop) {
                ((void (*)())p)();
                vTaskDelay(pdMS_TO_TICKS(25));
            }
            xSemaphoreGive(serviceDone);
            vTaskDelete(nullptr);
        },
        "music", 5120, (void *)fn, 2, nullptr, 1
    );
    if (ok != pdPASS) {
        Serial.println("No memory for the music task");
        xSemaphoreGive(serviceDone);
    }
}
void stopService() {
    serviceStop = true;
    if (serviceDone) xSemaphoreTake(serviceDone, pdMS_TO_TICKS(3000));
}

} // namespace plat
#endif
