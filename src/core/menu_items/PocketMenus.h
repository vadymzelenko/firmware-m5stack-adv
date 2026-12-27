#pragma once
#include <MenuItemInterface.h>

// Entries that open one of the pocket apps directly.
class PocketMenu : public MenuItemInterface {
public:
    using MenuItemInterface::MenuItemInterface;
    bool hasTheme() override { return false; }
    const String &themePath() override {
        static const String none;
        return none;
    }
};

class MusicMenu : public PocketMenu {
public:
    MusicMenu() : PocketMenu("Music") {}
    void optionsMenu() override;
    void drawIcon(float scale) override;
};

class NotesMenu : public PocketMenu {
public:
    NotesMenu() : PocketMenu("Notes") {}
    void optionsMenu() override;
    void drawIcon(float scale) override;
};

class PhoneMenu : public PocketMenu {
public:
    PhoneMenu() : PocketMenu("Phone") {}
    void optionsMenu() override;
    void drawIcon(float scale) override;
};
