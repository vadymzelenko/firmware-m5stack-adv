#include "OthersMenu.h"

#include "core/display.h"
#include "core/utils.h"
#include "modules/badusb_ble/ducky_typer.h"
#include "modules/bjs_interpreter/interpreter.h"
#include "modules/others/clicker.h"
#include "modules/others/ibutton.h"
#include "modules/others/mic.h"
#include "modules/others/qrcode_menu.h"
#include "modules/others/tururururu.h"
#include "modules/others/u2f.h"
#include "modules/pocket/music.h"
// Removed: #include "modules/others/timer.h"

void OthersMenu::optionsMenu() {
    options = {
        {"QRCodes",      qrcode_menu                  },
        {"Megalodon",    shark_setup                  },

#if defined(HAS_MICROPHONE)
        {"Microphone",   [this]() { micMenu(); }      }, //@deveclipse
#endif

// New consolidated BadUSB & HID submenu
#if !defined(LITE_VERSION)
        {"BadUSB & HID", [this]() { badUsbHidMenu(); }},
#endif

#ifndef LITE_VERSION
        {"iButton",      setup_ibutton                },
#endif

        // Timer removed - moved to another "Clock"
    };

    addOptionToMainMenu();
    loopOptions(options, MENU_TYPE_SUBMENU, "Tools");
}

void OthersMenu::badUsbHidMenu() {
    music::yieldFor(40000, 20000);
    options = {
#ifndef LITE_VERSION
        {"BadUSB",       [=]() { ducky_setup(hid_usb, false); }   },
        {"USB Keyboard", [=]() { ducky_keyboard(hid_usb, false); }},
#endif

#ifdef USB_as_HID
        {"USB Clicker",  clicker_setup                            },
        {"USB U2F",      u2f_setup                                },
#endif

        {"Back",         []() {}              },
    };

    loopOptions(options, MENU_TYPE_SUBMENU, "BadUSB & HID");
}

void OthersMenu::micMenu() {
    options = {
#if defined(HAS_MICROPHONE)
        {"Spectrum", []() { music::suspend(); mic_test(); }      },
        {"Record",   []() { music::suspend(); mic_record_app(); }},
#endif
        {"Back",     []() {}},
    };

    loopOptions(options, MENU_TYPE_SUBMENU, "Microphone");
}
