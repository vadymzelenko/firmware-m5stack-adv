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
bool charging();
std::string clockText(); // "12:45", empty when the time is unknown
bool sdPresent();        // state only, does not try to mount
bool wifiOn();

// Small settings kept in NVS (survive a reboot and a card change).
bool loadBlob(const char *key, void *data, size_t size);
void saveBlob(const char *key, const void *data, size_t size);
std::string loadString(const char *key);
void saveString(const char *key, const std::string &value);

void screen(bool on);  // backlight and panel
void keepAwake();      // holds off Bruce's own dimmer
void freeForAudio();   // stops other sound output; the radios too when the player would not fit next to them
bool roomForAudio();   // the player fits into the memory as it is
bool room(uint32_t bytes, uint32_t block); // this much is free, and this much of it in one piece
void dropIdleWifi();   // switches off a WiFi that is on, but neither connected nor an access point


// JavaScript. Both return true when there is an error and fill it in.
struct ScriptError {
    int line = 0, column = 0;
    std::string text;
};
bool checkScript(const char *text, size_t size, ScriptError &error); // syntax only; text[size] must be 0
bool runScript(const std::string &path, ScriptError &error);          // returns when the script has ended

// Background task that calls fn about every 25 ms. One at a time.
void startService(void (*fn)());
void stopService(); // returns when fn is not running any more

} // namespace plat
