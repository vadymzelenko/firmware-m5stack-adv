#ifndef __MAIN_MENU_H__
#define __MAIN_MENU_H__

#include <MenuItemInterface.h>

#include "menu_items/BleMenu.h"
#include "menu_items/ClockMenu.h"
#include "menu_items/ConfigMenu.h"
#include "menu_items/ConnectMenu.h"
#include "menu_items/FMMenu.h"
#include "menu_items/IRMenu.h"
#include "menu_items/OthersMenu.h"
#include "menu_items/PocketMenus.h"
#include "menu_items/RFMenu.h"
#include "menu_items/ScriptsMenu.h"
#include "menu_items/WifiMenu.h"
#include "menu_items/WireToolsMenu.h"
#include "modules/pocket/icons.h"

class MainMenu {
public:
    PocketMenu musicMenu, filesMenu, notesMenu, codeMenu, phoneMenu;
    BleMenu bleMenu;
    ClockMenu clockMenu;
    ConnectMenu connectMenu;
    ConfigMenu configMenu;
    FMMenu fmMenu;
    IRMenu irMenu;
    OthersMenu othersMenu;
    RFMenu rfMenu;
    ScriptsMenu scriptsMenu;
    WifiMenu wifiMenu;
    WireToolsMenu wireToolsMenu;

    MainMenu();

    void begin(void);
    std::vector<MenuItemInterface *> getItems(void) { return _menuItems; }
    void hideAppsMenu();

private:
    struct Entry {
        MenuItemInterface *item;
        const char *id, *name;
        gfx::Icon icon;
        bool exclusive;
        void (*close)();
    };
    void launch(const Entry &entry);
    std::vector<Entry> _entries;
    std::vector<MenuItemInterface *> _menuItems;
};
extern MainMenu mainMenu;

#endif
