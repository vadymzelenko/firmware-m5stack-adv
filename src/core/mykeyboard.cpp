#include "mykeyboard.h"
#include "core/wifi/wifi_common.h"
#include "modules/pocket/ui.h"
#include "sd_functions.h"
#include "utils.h"
#include <globals.h>

// Retrieves the current keyStroke from InputHandler, resets it after use.
// This function is used in loopTask to get the latest key press.
static SemaphoreHandle_t inputLock_ = nullptr;
static StaticSemaphore_t inputLockStorage;

void inputLockInit() {
    if (inputLock_ == nullptr) inputLock_ = xSemaphoreCreateRecursiveMutexStatic(&inputLockStorage);
}

void inputLock() {
    if (inputLock_ != nullptr) xSemaphoreTakeRecursive(inputLock_, portMAX_DELAY);
}

void inputUnlock() {
    if (inputLock_ != nullptr) xSemaphoreGiveRecursive(inputLock_);
}

keyStroke _getKeyPress() {
    // Waiting on the mutex instead of suspending the input task: the writer finishes its
    // update and releases, so neither side is ever frozen mid-allocation.
    inputLock();
    keyStroke key = KeyStroke;
    KeyStroke.Clear();
    inputUnlock();
    return key;
} // Returns a keyStroke that the keyboards won't recognize by default

/*********************************************************************
** Function: checkNumberShortcutPress
** location: mykeyboard.cpp
** return the pressed number
**********************************************************************/
int checkNumberShortcutPress() {
    // shortctus to quickly select options
    keyStroke key = _getKeyPress();
    for (auto i : key.word) {
        char c;
        for (c = '1'; c <= '9'; c++)
            if (i == c) return (c - '1');
    }
    // else
    return -1;
}

/*********************************************************************
** Function: checkLetterShortcutPress
** location: mykeyboard.cpp
** return the pressed letter
**********************************************************************/
char checkLetterShortcutPress() {
    // shortctus to quickly select options
    keyStroke key = _getKeyPress();
    for (auto i : key.word) {
        char c;
        for (c = 'a'; c <= 'z'; c++)
            if (i == c) return (c);
        for (c = 'A'; c <= 'Z'; c++)
            if (i == c) return (c);
    }
    // else
    return -1;
}

// All text fields of the firmware. Returns the text, or the ASCII ESC character when cancelled.
static String typeText(const String &text, int maxSize, const String &title, const char *allowed, bool mask) {
    std::string value = text.c_str();
    bool layout = ui::cyrillic;
    ui::cyrillic = false; // passwords, addresses and names of networks
    ui::Input rules;
    rules.allowed = allowed;
    rules.mask = mask;
    bool ok;
    {
        kbd::Capture capture;
        ok = ui::prompt(title.c_str(), value, maxSize, rules);
    }
    ui::cyrillic = layout;
    gfx::clear(gfx::colors().bg);
    return ok ? String(value.c_str()) : String("\x1B");
}

String keyboard(const String &text, int maxSize, const String &title, bool mask) {
    return typeText(text, maxSize, title, nullptr, mask);
}
String hex_keyboard(const String &text, int maxSize, const String &title, bool mask) {
    return typeText(text, maxSize, title, "0123456789abcdefABCDEF ", mask);
}
String num_keyboard(const String &text, int maxSize, const String &title, bool mask) {
    return typeText(text, maxSize, title, "0123456789.", mask);
}

void powerOff() { displayWarning("Not available", true); }
void goToDeepSleep() {
#if DEEPSLEEP_WAKEUP_PIN >= 0

#if SOC_PM_SUPPORT_EXT0_WAKEUP
    esp_sleep_enable_ext0_wakeup((gpio_num_t)DEEPSLEEP_WAKEUP_PIN, DEEPSLEEP_PIN_ACT);
#elif SOC_PM_SUPPORT_EXT1_WAKEUP
    esp_sleep_enable_ext1_wakeup((gpio_num_t)DEEPSLEEP_WAKEUP_PIN, ESP_EXT1_WAKEUP_ANY_LOW);
#endif
    esp_deep_sleep_start();
#else
    displayWarning("Not available", true);
#endif
}

void checkReboot() {}
