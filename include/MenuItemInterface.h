#ifndef __MENU_ITEM_INTERFACE_H__
#define __MENU_ITEM_INTERFACE_H__

#include "core/display.h"
#include <globals.h>

// An entry of the desktop (see MainMenu).
class MenuItemInterface {
public:
    virtual ~MenuItemInterface() = default;
    virtual void optionsMenu(void) = 0;
    String getName() const { return String(_name); }

protected:
    MenuItemInterface(const char *name) : _name(name) {}

private:
    const char *_name; // also used in the settings file (hidden apps), so it must not change
};

#endif
