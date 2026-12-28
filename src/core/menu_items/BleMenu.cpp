#include "BleMenu.h"
#include "core/display.h"
#include "core/utils.h"
#include "modules/badusb_ble/ducky_typer.h"
#include "modules/ble/ble_common.h"
#include "modules/ble/ble_ninebot.h"
#include "modules/ble/ble_spam.h"
#if !defined(LITE_VERSION)
#include "modules/ble/BLE_Suite.h"
#else
#include "modules/ble/ble_sniffer.h"
#endif
#include <globals.h>

void BleMenu::optionsMenu() {
    options.clear();
#if !defined(LITE_VERSION)
    if (BLEConnected) {
        options.push_back({"Disconnect", [=]() {
                               BLEDevice::deinit();
                               BLEConnected = false;
                               delete hid_ble;
                               hid_ble = nullptr;
                           }});
    }
#endif
#if !defined(LITE_VERSION)
    options.push_back({"Media Cmds", [=]() { MediaCommands(hid_ble, true); }});
    options.push_back({"BLE Scan", ble_scan});
    options.push_back({"iBeacon", [=]() {
                           ibeacon("Bruce", "e4c159a0-8c82-11e6-bdf4-0800200c9a66", 0x004C);
                       }});
    options.push_back({"Bad BLE", [=]() { ducky_setup(hid_ble, true); }});
    options.push_back({"BLE Keyboard", [=]() { ducky_keyboard(hid_ble, true); }});
#endif
    options.push_back({"BLE Spam", [=]() { spamMenu(); }});

#if !defined(LITE_VERSION)
    options.push_back({"BLE Suite", [=]() { BleSuiteMenu(); }});
    options.push_back({"Ninebot", [=]() { BLENinebot(); }});
    options.push_back({"Presenter mode", [=]() { PresenterMode(hid_ble, true); }});
#else
    options.push_back({"BLE Sniffer", [=]() { BLE_SnifferMenu(); }});
#endif
    addOptionToMainMenu();

    loopOptions(options, MENU_TYPE_SUBMENU, "Bluetooth", 0, false);
}
