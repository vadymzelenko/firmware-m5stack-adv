#include "PocketMenus.h"
#include "core/wifi/webInterface.h"
#include "modules/pocket/files.h"
#include "modules/pocket/player.h"

void MusicMenu::optionsMenu() { musicPlayer(); }
void NotesMenu::optionsMenu() { notesApp(); }
void PhoneMenu::optionsMenu() { loopOptionsWebUi(); }

// Icons span about 60 x 60 pixels at scale 1.
void MusicMenu::drawIcon(float s) {
    clearIconArea();
    uint16_t c = bruceConfig.priColor;
    int r = s * 9, stem = max(2, (int)(s * 5)), left = iconCenterX - s * 17, right = iconCenterX + s * 20;
    int top = iconCenterY - s * 28, bottom = iconCenterY + s * 20;
    tft.fillCircle(left, bottom, r, c);
    tft.fillCircle(right, bottom - s * 6, r, c);
    tft.fillRect(left + r - stem + 1, top + s * 6, stem, bottom - top - s * 6, c);
    tft.fillRect(right + r - stem + 1, top, stem, bottom - top - s * 6, c);
    int beam = max(3, (int)(s * 11)), x0 = left + r - stem + 1, x1 = right + r;
    tft.fillTriangle(x0, top + s * 6, x1, top, x0, top + s * 6 + beam, c);
    tft.fillTriangle(x1, top, x1, top + beam, x0, top + s * 6 + beam, c);
}

void NotesMenu::drawIcon(float s) {
    clearIconArea();
    uint16_t c = bruceConfig.priColor, bg = bruceConfig.bgColor;
    int w = s * 44, h = s * 58, x = iconCenterX - w / 2, y = iconCenterY - h / 2;
    int t = max(1, (int)(s * 3));
    tft.fillRoundRect(x, y, w, h, s * 5, c);
    tft.fillRoundRect(x + t, y + t, w - 2 * t, h - 2 * t, s * 3, bg);
    for (int i = 0; i < 4; i++) {
        int lineW = i == 3 ? w / 3 : w - 6 * t;
        tft.fillRect(x + 3 * t, y + s * (12 + i * 11), lineW, max(1, (int)(s * 3)), c);
    }
}

void PhoneMenu::drawIcon(float s) {
    clearIconArea();
    uint16_t c = bruceConfig.priColor, bg = bruceConfig.bgColor;
    int w = s * 34, h = s * 60, x = iconCenterX - w / 2, y = iconCenterY - h / 2;
    int t = max(1, (int)(s * 3)), cap = max(2, (int)(s * 8));
    tft.fillRoundRect(x, y, w, h, s * 6, c);
    tft.fillRect(x + t, y + cap, w - 2 * t, h - 2 * cap, bg);
    // Up and down arrows: files go both ways
    int a = s * 6, l = iconCenterX - s * 7, r = iconCenterX + s * 7, stem = max(1, (int)(s * 3));
    tft.fillTriangle(l - a, iconCenterY - s * 4, l + a, iconCenterY - s * 4, l, iconCenterY - s * 13, c);
    tft.fillRect(l - stem / 2, iconCenterY - s * 4, stem, s * 16, c);
    tft.fillTriangle(r - a, iconCenterY + s * 4, r + a, iconCenterY + s * 4, r, iconCenterY + s * 13, c);
    tft.fillRect(r - stem / 2, iconCenterY - s * 12, stem, s * 16, c);
}
