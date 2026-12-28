#include "main_menu.h"
#include "core/wifi/webInterface.h"
#include "display.h"
#include "modules/bjs_interpreter/interpreter.h"
#include "modules/pocket/files.h"
#include "modules/pocket/gfx.h"
#include "modules/pocket/music.h"
#include "modules/pocket/player.h"
#include "modules/pocket/settings_api.h"
#include "modules/pocket/shell.h"
#include "modules/pocket/ui.h"
#include "mykeyboard.h"
#include "utils.h"
#include <globals.h>

using gfx::Icon;

// The desktop shows them in this order. "exclusive" apps need most of the memory: the music waits until they
// are closed. The other ones let it play, and call music::suspend() or yieldFor() for single tools.
MainMenu::MainMenu()
    : musicMenu("Music", [] { musicPlayer(); }), filesMenu("Files", fileManager), notesMenu("Notes", notesApp),
      codeMenu("Code", codeApp), phoneMenu("Phone", loopOptionsWebUi) {
    _entries = {
        {&musicMenu,     "music",    "Music",     Icon::Music,     false, music::stop     },
        {&filesMenu,     "files",    "Files",     Icon::Folder,    false, closeFileManager},
        {&notesMenu,     "notes",    "Notes",     Icon::Note,      false, closeNotes      },
        {&codeMenu,      "code",     "Code",      Icon::Code,      false, closeCode       },
        {&phoneMenu,     "phone",    "Phone",     Icon::Phone,     true,  closePhone      },
        {&wifiMenu,      "wifi",     "WiFi",      Icon::Wifi,      false, nullptr         },
        {&bleMenu,       "ble",      "BLE",       Icon::Bluetooth, true,  nullptr         },
        {&rfMenu,        "rf",       "RF",        Icon::Antenna,   true,  nullptr         },
        {&fmMenu,        "fm",       "FM",        Icon::Radio,     true,  nullptr         },
        {&irMenu,        "ir",       "IR",        Icon::Remote,    false, nullptr         },
        {&scriptsMenu,   "scripts",  "Scripts",   Icon::Terminal,  false, nullptr         },
        {&clockMenu,     "clock",    "Clock",     Icon::Clock,     false, nullptr         },
        {&othersMenu,    "tools",    "Tools",     Icon::Tools,     false, nullptr         },
        {&connectMenu,   "connect",  "Transfer",  Icon::Windows,   true,  nullptr         },
        {&wireToolsMenu, "wires",    "Wires",     Icon::Wires,     true,  nullptr         },
        {&configMenu,    "settings", "Settings",  Icon::Gear,      false, nullptr         },
    };
    for (Entry &e : _entries) _menuItems.push_back(e.item);
}

// One round: the desktop (or the window that was asked for with a global key) and the app chosen there.
void MainMenu::begin() {
    returnToMenu = false;
    std::vector<shell::App> apps;
    const std::vector<String> &hidden = bruceConfig.disabledMenus;
    for (const Entry &e : _entries)
        if (std::find(hidden.begin(), hidden.end(), e.item->getName()) == hidden.end())
            apps.push_back({e.id, e.name, e.icon, e.close});
    shell::setApps(std::move(apps));
    ui::onWait = [] {
        checkReboot();
        // A script was started over serial or from the phone, or the phone changed the colours
        return interpreter_state > 0 || settings::takeLookChanged();
    };

    if (!interpreterTaskHandler) music::resume();

    kbd::Capture capture; // held from one app to the next, so the state of Alt is not lost
    std::string id;
    if (!shell::takeTarget(id)) id = shell::desktop();
    if (id == shell::WINDOWS) id = shell::windowSwitcher();
    if (shell::leaving() || id == shell::DESKTOP) return;
    ui::onWait = nullptr;
    for (const Entry &e : _entries)
        if (id == e.id) launch(e);
}

void MainMenu::launch(const Entry &e) {
    if (e.exclusive && music::active()) {
        const bool playing = music::now().audio.state == audio::State::Playing;
        music::suspend();
        if (playing) ui::message(std::string("The music goes on after ") + e.name, 1000);
    }
    options.clear();
    options.shrink_to_fit();
    if (static_cast<void *>(e.item) == &musicMenu || static_cast<void *>(e.item) == &filesMenu ||
        static_cast<void *>(e.item) == &notesMenu || static_cast<void *>(e.item) == &codeMenu) {
        e.item->optionsMenu();
        return;
    }
    kbd::Release release; // the other apps use the classic input
    gfx::clear(gfx::colors().bg);
    menuTrace = MenuTrace();
    const auto item = static_cast<void *>(e.item);
    const bool stays = item != &clockMenu && item != &configMenu && item != &phoneMenu; // these find back themselves
    do { // a tool that has ended leads back to the menu it was started from
        menuTitle = e.name;
        returnToMenu = false;
        menuTrace.start = menuTrace.last;
        menuTrace.last = -2;
        e.item->optionsMenu();
        if (!e.exclusive && !interpreterTaskHandler) music::resume(); // a tool has interrupted it
    } while (stays && menuTrace.last >= 0 && !menuTrace.desktop && !shell::leaving() && interpreter_state <= 0);
    // A WiFi that was only used to look around costs as much memory as the player
    if (item == &wifiMenu && (music::active() || music::suspended())) plat::dropIdleWifi();
}

/*********************************************************************
**  Function: hideAppsMenu
**  Menu to Hide or show menus
**********************************************************************/

void MainMenu::hideAppsMenu() {
    auto items = this->getItems();
    int index = 0;
RESTART: // using gotos to avoid stackoverflow after many choices
    options.clear();
    for (auto item : items) {
        String label = item->getName();
        std::vector<String> l = bruceConfig.disabledMenus;
        bool enabled = find(l.begin(), l.end(), label) == l.end();
        options.push_back(
            {label,
             [this, label, enabled]() {
                 if (enabled) bruceConfig.addDisabledMenu(label);
                 else bruceConfig.removeDisabledMenu(label);
             },
             enabled}
        );
    }
    options.push_back({"Show All", [=]() { bruceConfig.disabledMenus.clear(); }});
    addOptionToMainMenu();
    index = loopOptions(options, index);
    bruceConfig.saveFile();
    if (!returnToMenu && index >= 0) goto RESTART;
}
