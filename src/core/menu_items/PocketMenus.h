#pragma once
#include <MenuItemInterface.h>

// Entries that open one of the pocket apps directly.
class PocketMenu : public MenuItemInterface {
public:
    PocketMenu(const char *name, void (*open)()) : MenuItemInterface(name), _open(open) {}
    void optionsMenu() override { _open(); }

private:
    void (*_open)();
};
