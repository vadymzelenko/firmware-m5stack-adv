#ifndef POCKET_HOST
#include "settings_api.h"
#include "core/config.h"
#include "core/configPins.h"
#include "core/led_control.h"
#include "core/main_menu.h"
#include "core/settings.h"
#include "core/settingsColor.h"
#include "core/startup_app.h"
#include "music.h"
#include "player.h"
#include <ArduinoJson.h>
#include <atomic>
#include <functional>
#include <globals.h>

namespace settings {

namespace {

std::atomic<bool> lookChanged{false};

enum Kind : uint8_t {
    Bool,
    Range,  // min..max
    Choice, // index into choices, which the page translates
    Named,  // one of the names filled in by options()
    Text,   // min..max characters
    Secret, // like Text, but never sent to the page
    Color,  // #rrggbb
    Style,
    Toggles, // a set of names that are switched on and off: "+Name" or "-Name"
    Forget,  // a list of names that can be removed
};

struct Item {
    const char *group, *key;
    Kind kind;
    float min, max, step;
    const char *extra; // unit of a Range, choices of a Choice separated by |
    std::function<void(JsonVariant)> get;
    std::function<void(const String &)> set;
    std::function<void(JsonArray)> names = nullptr;
};

String hex(uint32_t rgb) {
    char b[8];
    snprintf(b, sizeof(b), "#%06x", (unsigned)(rgb & 0xFFFFFF));
    return b;
}
uint32_t parseHex(const String &s) { return strtoul(s.c_str() + 1, nullptr, 16); }
uint32_t from565(uint16_t c) {
    return (uint32_t)((c >> 11) * 255 / 31) << 16 | (uint32_t)(((c >> 5) & 63) * 255 / 63) << 8 | (c & 31) * 255 / 31;
}
uint16_t to565(uint32_t c) { return (c >> 19 & 31) << 11 | (c >> 10 & 63) << 5 | (c >> 3 & 31); }

void look() {
    bruceConfig.saveFile();
    lookChanged = true;
}
void restartLed() { beginLed(); }

#define GET(expr) [](JsonVariant v) { v.set(expr); }
#define SET(code) [](const String &s) { code; }

const std::vector<Item> &table() {
    static const std::vector<Item> items = {
        {"look", "style", Style, 0, 0, 0, "",
         [](JsonVariant v) {
             v.set(-1);
             for (int i = 0; i < UI_COLOR_COUNT; i++)
                 if (UI_COLORS[i].priColor == bruceConfig.priColor && UI_COLORS[i].bgColor == bruceConfig.bgColor) v.set(i);
         },
         [](const String &s) {
             int i = s.toInt();
             if (i < 0 || i >= UI_COLOR_COUNT) return;
             bruceConfig.priColor = UI_COLORS[i].priColor;
             bruceConfig.secColor = UI_COLORS[i].secColor;
             bruceConfig.bgColor = UI_COLORS[i].bgColor;
             look();
         },
         [](JsonArray a) {
             for (int i = 0; i < UI_COLOR_COUNT; i++) {
                 JsonArray e = a.add<JsonArray>();
                 e.add(UI_COLORS[i].name);
                 e.add(hex(from565(UI_COLORS[i].priColor)));
                 e.add(hex(from565(UI_COLORS[i].bgColor)));
             }
         }},
        {"look", "accent", Color, 0, 0, 0, "", GET(hex(from565(bruceConfig.priColor))), SET(bruceConfig.priColor = to565(parseHex(s)); look())},
        {"look", "background", Color, 0, 0, 0, "", GET(hex(from565(bruceConfig.bgColor))), SET(bruceConfig.bgColor = to565(parseHex(s)); look())},
        {"look", "bright", Range, 20, 100, 5, "%", GET(bruceConfig.bright), SET(setBrightness(s.toInt(), true))},
        {"look", "dim", Range, 0, 60, 10, "s", GET(bruceConfig.dimmerSet), SET(bruceConfig.setDimmer(s.toInt()))},
        {"look", "flip", Bool, 0, 1, 1, "", GET(bruceConfigPins.rotation != ROTATION),
         [](const String &s) {
             bruceConfigPins.setRotation(s == "1" ? (ROTATION + 2) % 4 : ROTATION);
             tft.setRotation(bruceConfigPins.rotation);
             lookChanged = true;
         }},

        {"led", "ledEffect", Choice, 0, 9, 1, "solid|breathe|cycle|wheel|chase|tail|rainbow|rainbowBreathe|disco|fire", GET(bruceConfig.ledEffect), SET(bruceConfig.setLedEffect(s.toInt()); restartLed())},
        {"led", "ledColor", Color, 0, 0, 0, "", GET(hex(bruceConfig.ledColor)), SET(bruceConfig.setLedColor(parseHex(s)); restartLed())},
        {"led", "ledBright", Range, 0, 100, 5, "%", GET(bruceConfig.ledBright), SET(bruceConfig.setLedBright(s.toInt()); setLedBrightness(s.toInt()))},
        {"led", "ledSpeed", Range, 1, 10, 1, "", GET(bruceConfig.ledEffectSpeed), SET(bruceConfig.setLedEffectSpeed(s.toInt()))},
        {"led", "ledBlink", Bool, 0, 1, 1, "", GET(bruceConfig.ledBlinkEnabled != 0), SET(bruceConfig.setLedBlinkEnabled(s.toInt()))},

        {"sound", "playerVolume", Range, 0, audio::VOLUME_STEPS, 1, "", GET(music::storedVolume()), SET(music::storeVolume(s.toInt()))},
        {"sound", "lockAfter", Range, 0, 120, 5, "s", GET(playerLockSeconds()), SET(setPlayerLockSeconds(s.toInt()))},
        {"sound", "sounds", Bool, 0, 1, 1, "", GET(bruceConfig.soundEnabled != 0), SET(bruceConfig.setSoundEnabled(s.toInt()))},
        {"sound", "soundVolume", Range, 0, 100, 5, "%", GET(bruceConfig.soundVolume), SET(bruceConfig.setSoundVolume(s.toInt()))},

        {"time", "clock24", Bool, 0, 1, 1, "", GET(bruceConfig.clock24hr), SET(bruceConfig.setClock24Hr(s == "1"))},
        {"time", "ntp", Bool, 0, 1, 1, "", GET(bruceConfig.automaticTimeUpdateViaNTP), SET(bruceConfig.setAutomaticTimeUpdateViaNTP(s == "1"))},
        {"time", "timezone", Range, -12, 14, 0.25, "h", GET(bruceConfig.tmz), SET(bruceConfig.setTmz(s.toFloat()))},
        {"time", "dst", Bool, 0, 1, 1, "", GET(bruceConfig.dst), SET(bruceConfig.setDST(s == "1"))},

        {"wifi", "apName", Text, 1, 32, 0, "", GET(bruceConfig.wifiAp.ssid), SET(bruceConfig.setWifiApCreds(s, bruceConfig.wifiAp.pwd))},
        {"wifi", "apPassword", Secret, 8, 63, 0, "", nullptr, SET(bruceConfig.setWifiApCreds(bruceConfig.wifiAp.ssid, s))},
        {"wifi", "wifiStart", Bool, 0, 1, 1, "", GET(bruceConfig.wifiAtStartup != 0), SET(bruceConfig.setWifiAtStartup(s.toInt()))},
        {"wifi", "networks", Forget, 0, 0, 0, "", nullptr, SET(bruceConfig.wifi.erase(s); bruceConfig.saveFile()),
         [](JsonArray a) {
             for (auto &n : bruceConfig.wifi) a.add(n.first);
         }},

        {"apps", "apps", Toggles, 0, 0, 0, "", nullptr,
         [](const String &s) {
             if (s[0] == '+') bruceConfig.removeDisabledMenu(s.substring(1));
             else if (s != "-Config") bruceConfig.addDisabledMenu(s.substring(1)); // no way back without it
             bruceConfig.saveFile();
         },
         [](JsonArray a) {
             const auto &off = bruceConfig.disabledMenus;
             for (MenuItemInterface *m : mainMenu.getItems()) {
                 String name = m->getName();
                 if (name == "Config") continue;
                 JsonArray e = a.add<JsonArray>();
                 e.add(name);
                 e.add(std::find(off.begin(), off.end(), name) == off.end());
             }
         }},
        {"apps", "startupApp", Named, 0, 0, 0, "", GET(bruceConfig.startupApp), SET(bruceConfig.setStartupApp(s)),
         [](JsonArray a) {
             a.add("");
             for (const String &n : startupApp.getAppNames()) a.add(n);
         }},

        {"system", "instantBoot", Bool, 0, 1, 1, "", GET(bruceConfig.instantBoot != 0), SET(bruceConfig.instantBoot = s.toInt(); bruceConfig.saveFile())},
        {"system", "bleName", Text, 1, 30, 0, "", GET(bruceConfigPins.bleName), SET(bruceConfigPins.setBleName(s))},
        {"system", "usbLayout", Choice, 0, 13, 1, "=US International|Danish|English (UK)|French (AZERTY)|German|Hungarian|Italian|Polish|Portuguese (Brazil)|Portuguese (Portugal)|Slovenian|Spanish|Swedish|Turkish", GET(bruceConfig.badUSBBLEKeyboardLayout), SET(bruceConfig.setBadUSBBLEKeyboardLayout(s.toInt()))},
        {"system", "usbDelay", Range, 0, 500, 10, "ms", GET(bruceConfig.badUSBBLEKeyDelay), SET(bruceConfig.setBadUSBBLEKeyDelay(s.toInt()))},
        {"system", "devMode", Bool, 0, 1, 1, "", GET(bruceConfig.devMode != 0), SET(bruceConfig.setDevMode(s.toInt()))},
    };
    return items;
}

bool number(const std::string &s, float &out) {
    char *end;
    out = strtof(s.c_str(), &end);
    return !s.empty() && !*end && std::isfinite(out);
}

} // namespace

std::string json() {
    static const char *const kinds[] = {"bool", "range", "choice", "named", "text", "secret", "color", "style", "toggles", "forget"};
    JsonDocument doc;
    JsonArray items = doc["items"].to<JsonArray>();
    for (const Item &i : table()) {
        JsonObject o = items.add<JsonObject>();
        o["g"] = i.group;
        o["k"] = i.key;
        o["t"] = kinds[i.kind];
        if (i.get) i.get(o["v"].to<JsonVariant>());
        if (i.kind == Range || i.kind == Text || i.kind == Secret) {
            o["min"] = i.min;
            o["max"] = i.max;
        }
        if (i.kind == Range) o["step"] = i.step;
        if (*i.extra) o["x"] = i.extra;
        if (i.names) i.names(o["n"].to<JsonArray>());
    }
    std::string out;
    serializeJson(doc, out);
    return out;
}

bool apply(const std::string &key, const std::string &value, std::string &error) {
    float n = 0;
    if (key == "now") { // local time of the phone, seconds since 1970
        char *end;
        unsigned long t = strtoul(value.c_str(), &end, 10);
        if (*end || t < 1735689600UL || t > 4102444800UL) {
            error = "Wrong time";
            return false;
        }
        rtc.setTime(t);
        clock_set = true;
        struct timeval tv = {.tv_sec = (time_t)t};
        settimeofday(&tv, nullptr);
        return true;
    }
    for (const Item &i : table()) {
        if (key != i.key) continue;
        bool ok = true;
        switch (i.kind) {
            case Bool: ok = value == "0" || value == "1"; break;
            case Range:
            case Choice: ok = number(value, n) && n >= i.min && n <= i.max; break;
            case Style: ok = number(value, n); break;
            case Text:
            case Secret: ok = value.size() >= i.min && value.size() <= i.max; break;
            case Color:
                ok = value.size() == 7 && value[0] == '#' && value.find_first_not_of("0123456789abcdefABCDEF", 1) == std::string::npos;
                break;
            case Toggles: ok = value.size() > 1 && (value[0] == '+' || value[0] == '-'); break;
            case Named: {
                JsonDocument doc;
                i.names(doc.to<JsonArray>());
                ok = false;
                for (JsonVariant v : doc.as<JsonArray>()) ok |= value == v.as<const char *>();
                break;
            }
            case Forget: ok = !value.empty(); break;
        }
        if (!ok) {
            error = i.kind == Secret ? "The password needs at least 8 characters" : "This value is not possible";
            return false;
        }
        i.set(String(value.c_str()));
        return true;
    }
    error = "Unknown setting";
    return false;
}

bool takeLookChanged() { return lookChanged.exchange(false); }

} // namespace settings
#endif
