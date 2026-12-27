#pragma once
// Everything the pocket apps need from the system, so the same sources also build in test/host.
#include <cstdint>
#include <string>

#include "core/kbd_events.h"
#ifdef POCKET_HOST
#include "host_plat.h"
#else
#include <Arduino.h>
#endif

namespace plat {

// Mount points for POSIX file access.
extern const char *SD_ROOT; // "/sd"
bool sdReady();                   // mounts the card when needed
void idle();                      // short yield inside long loops
uint32_t freeHeap();
uint32_t random32();
int batteryPercent(); // -1 when unknown

// Small settings kept in NVS (survive a reboot and a card change).
bool loadBlob(const char *key, void *data, size_t size);
void saveBlob(const char *key, const void *data, size_t size);
std::string loadString(const char *key);
void saveString(const char *key, const std::string &value);

void screen(bool on);  // backlight and panel
void keepAwake();      // holds off Bruce's own dimmer
void freeForAudio();   // stops WebUI, WiFi, BLE and other sound output, and gives their RAM back

} // namespace plat
