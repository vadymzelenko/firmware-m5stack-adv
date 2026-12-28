#pragma once
// Drawing layer of the pocket apps (player, files, notes): flicker free UTF-8 text in three sizes and
// flat shapes. The same code runs on the device (TFT_eSPI) and in test/host (frame buffer).
#include <cstddef>
#include "icons.h"
#include <algorithm>
#include <cstdint>

namespace gfx {

constexpr int W = 240;
constexpr int H = 135;

enum Size : uint8_t {
    S, // 6x8 cell
    M, // 9x12 cell, the 5x7 font scaled 1.5x with anti-aliasing
    L, // 12x16 cell
};
constexpr int cellW(Size s) { return s == S ? 6 : s == M ? 9 : 12; }
constexpr int cellH(Size s) { return s == S ? 8 : s == M ? 12 : 16; }

uint16_t blend(uint16_t a, uint16_t b, uint8_t t); // t = 0 -> a, 255 -> b

void clear(uint16_t color);
void fill(int x, int y, int w, int h, uint16_t color);
void frame(int x, int y, int w, int h, uint16_t color);
void roundFill(int x, int y, int w, int h, int r, uint16_t color);
// Rounded box with a one pixel outline and smooth corners. outside is the colour around it.
void box(int x, int y, int w, int h, int r, uint16_t inside, uint16_t outline, uint16_t outside);
// One row of ready pixels.
void pixels(int x, int y, int w, const uint16_t *colors);
void triangle(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t color);
void circleFill(int x, int y, int r, uint16_t color);

// Draws exactly `cells` character cells starting at (x, y): the text is cut or padded with bg.
void text(int x, int y, const char *s, int cells, Size size, uint16_t fg, uint16_t bg);
// Same, but the cells [from, to) are drawn inverted (cursor and selection).
void textMarked(int x, int y, const char *s, int cells, Size size, uint16_t fg, uint16_t bg, int from, int to);
// A colour for every cell, for highlighted source code.
void textCells(int x, int y, const char *s, int cells, Size size, const uint16_t *fg, uint16_t bg, int from, int to);
// Unpadded text, returns the width in pixels.
int label(int x, int y, const char *s, Size size, uint16_t fg, uint16_t bg);
int width(const char *s, Size size);
void centered(int y, const char *s, Size size, uint16_t fg, uint16_t bg);

// Theme colours derived from the Bruce theme.
struct Colors {
    uint16_t bg, text, dim, accent, panel, onAccent;
    uint16_t soft; // background of the selected item: a hint of the accent
    uint16_t line; // outlines that are not selected
    uint16_t bad;  // errors
};
Colors colors();

} // namespace gfx
