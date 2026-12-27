#include "style.h"
#include "core/config.h"
#include "core/kbd_events.h"
#include "core/led_control.h"
#include "core/settingsColor.h"
#include "ui.h"

namespace {
constexpr int ROWS = ui::LIST_ROWS;

void drawStyles(int selected, int top) {
    gfx::Colors c = gfx::colors();
    gfx::fill(0, ui::HEADER_H, gfx::W, gfx::H - ui::HEADER_H, c.bg);
    ui::header("Style", std::to_string(selected + 1) + "/" + std::to_string(UI_COLOR_COUNT));
    for (int line = 0; line < ROWS && top + line < UI_COLOR_COUNT; line++) {
        const ColorEntry &e = UI_COLORS[top + line];
        bool on = top + line == selected;
        int y = ui::BODY_Y + line * ui::ROW_H;
        uint16_t bg = on ? c.accent : c.bg, fg = on ? c.onAccent : c.text;
        if (on) gfx::fill(0, y, gfx::W, ui::ROW_H, bg);
        gfx::text(6, y + 2, e.name, 18, gfx::M, fg, bg);
        // Sample: main colour on the background of this style
        gfx::fill(192, y + 1, 42, ui::ROW_H - 2, on ? c.onAccent : c.text);
        gfx::fill(193, y + 2, 40, ui::ROW_H - 4, e.bgColor);
        gfx::fill(196, y + 4, 22, ui::ROW_H - 8, e.priColor);
        gfx::fill(220, y + 4, 10, ui::ROW_H - 8, e.secColor);
    }
    ui::footer("arrows=try  Enter=keep  Esc=cancel");
}

uint32_t ledFor(uint16_t c) { // same hue, a bit darker: the LED is very bright
    uint32_t r = (c >> 11) * 255 / 31, g = ((c >> 5) & 63) * 255 / 63, b = (c & 31) * 255 / 31;
    return (r * 6 / 10) << 16 | (g * 6 / 10) << 8 | (b * 6 / 10);
}
} // namespace

void stylePicker() {
    kbd::Capture capture;
    const uint16_t pri = bruceConfig.priColor, sec = bruceConfig.secColor, bg = bruceConfig.bgColor;
    int selected = 0, top = 0;
    for (int i = 0; i < UI_COLOR_COUNT; i++)
        if (UI_COLORS[i].priColor == pri && UI_COLORS[i].bgColor == bg) selected = i;

    auto apply = [&]() {
        const ColorEntry &e = UI_COLORS[selected];
        bruceConfig.priColor = e.priColor;
        bruceConfig.secColor = e.secColor;
        bruceConfig.bgColor = e.bgColor;
        if (selected < top) top = selected;
        if (selected >= top + ROWS) top = selected - ROWS + 1;
        drawStyles(selected, top);
    };
    apply();
    while (true) {
        kbd::Event ev = ui::waitKey();
        switch (ev.nav()) {
            case kbd::Up:
            case kbd::Left: selected = (selected + UI_COLOR_COUNT - 1) % UI_COLOR_COUNT; break;
            case kbd::Down:
            case kbd::Right:
            case kbd::Tab: selected = (selected + 1) % UI_COLOR_COUNT; break;
            case kbd::Enter: {
#ifdef HAS_RGB_LED
                bruceConfig.ledColor = ledFor(bruceConfig.priColor);
                if (bruceConfig.ledEffect == LED_EFFECT_SOLID) setLedColor(bruceConfig.ledColor);
#endif
                bruceConfig.saveFile();
                gfx::clear(bruceConfig.bgColor);
                return;
            }
            case kbd::Esc:
            case kbd::Backspace:
                bruceConfig.priColor = pri;
                bruceConfig.secColor = sec;
                bruceConfig.bgColor = bg;
                gfx::clear(bg);
                return;
            default: continue;
        }
        apply();
    }
}
