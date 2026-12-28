#include "gfx.h"
#include "logic/utf8.h"
#include <Fonts/unicode5x7.h>
#include <cmath>
#include <cstdlib>
#include <cstring>

#ifdef POCKET_HOST
#include "host_gfx.h"
#else
#include "core/display.h"
#include <globals.h>
#endif

namespace gfx {

// Coverage is 0..4: M mixes neighbouring source pixels (2 source -> 3 screen pixels per axis).
static inline uint8_t pixelAt(const uint8_t *g, int x, int y) { return x < 5 ? (g[x] >> y) & 1 : 0; }

static inline uint8_t coverage(const uint8_t *g, int px, int py, Size size) {
    if (size == S) return pixelAt(g, px, py) * 4;
    if (size == L) return pixelAt(g, px >> 1, py >> 1) * 4;
    int sx = px / 3 * 2 + (px % 3 == 2), sy = py / 3 * 2 + (py % 3 == 2);
    int dx = px % 3 == 1, dy = py % 3 == 1;
    return pixelAt(g, sx, sy) + pixelAt(g, sx + dx, sy) + pixelAt(g, sx, sy + dy) + pixelAt(g, sx + dx, sy + dy);
}

static uint16_t swap16(uint16_t c) { return (uint16_t)((c >> 8) | (c << 8)); }

uint16_t blend(uint16_t a, uint16_t b, uint8_t t) {
    auto mix = [t](int x, int y) { return x + (y - x) * t / 255; };
    return (uint16_t)((mix(a >> 11, b >> 11) << 11) | (mix((a >> 5) & 63, (b >> 5) & 63) << 5) | mix(a & 31, b & 31));
}

#ifdef POCKET_HOST
void clear(uint16_t color) { fill(0, 0, W, H, color); }
void fill(int x, int y, int w, int h, uint16_t color) {
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) hostPixel(x + i, y + j, color);
}
void frame(int x, int y, int w, int h, uint16_t color) {
    fill(x, y, w, 1, color);
    fill(x, y + h - 1, w, 1, color);
    fill(x, y, 1, h, color);
    fill(x + w - 1, y, 1, h, color);
}
void circleFill(int x, int y, int r, uint16_t color) {
    for (int j = -r; j <= r; j++)
        for (int i = -r; i <= r; i++)
            if (i * i + j * j <= r * r + r) hostPixel(x + i, y + j, color);
}
void roundFill(int x, int y, int w, int h, int r, uint16_t color) {
    fill(x + r, y, w - 2 * r, h, color);
    fill(x, y + r, w, h - 2 * r, color);
    circleFill(x + r, y + r, r, color);
    circleFill(x + w - 1 - r, y + r, r, color);
    circleFill(x + r, y + h - 1 - r, r, color);
    circleFill(x + w - 1 - r, y + h - 1 - r, r, color);
}
void triangle(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t color) {
    auto side = [](int ax, int ay, int bx, int by, int px, int py) {
        return (bx - ax) * (py - ay) - (by - ay) * (px - ax);
    };
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            int a = side(x0, y0, x1, y1, x, y), b = side(x1, y1, x2, y2, x, y), c = side(x2, y2, x0, y0, x, y);
            if ((a >= 0 && b >= 0 && c >= 0) || (a <= 0 && b <= 0 && c <= 0)) hostPixel(x, y, color);
        }
}
static void pushRow(int x, int y, int w, int h, const uint16_t *px) {
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) hostPixel(x + i, y + j, swap16(px[j * w + i]));
}
static void remoteText(int, int, const char *, Size, uint16_t, uint16_t) {}
static void finish(Colors &c) {
    c.soft = blend(c.bg, c.accent, 46);
    c.line = blend(c.bg, c.text, 64);
    c.bad = 0xF9A6;
}
Colors colors() {
    Colors c{0x0000, 0xFFFF, 0x8C71, 0xFD20, 0x2104, 0x0000, 0, 0, 0};
    finish(c);
    return c;
}
#else
void clear(uint16_t color) { tft.fillScreen(color); }
void fill(int x, int y, int w, int h, uint16_t color) {
    if (w > 0 && h > 0) tft.fillRect(x, y, w, h, color);
}
void frame(int x, int y, int w, int h, uint16_t color) { tft.drawRect(x, y, w, h, color); }
void roundFill(int x, int y, int w, int h, int r, uint16_t color) { tft.fillRoundRect(x, y, w, h, r, color); }
void triangle(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t color) {
    tft.fillTriangle(x0, y0, x1, y1, x2, y2, color);
}
void circleFill(int x, int y, int r, uint16_t color) { tft.fillCircle(x, y, r, color); }
static void pushRow(int x, int y, int w, int h, const uint16_t *px) {
    tft.setSwapBytes(false); // rows are already big endian
    tft.pushImage(x, y, w, h, (uint16_t *)px);
}
// Keeps the WebUI screen mirror working (it replays draw commands, not pixels).
static void remoteText(int x, int y, const char *s, Size size, uint16_t fg, uint16_t bg) {
    if (!tft.getLogging()) return;
    tft.setTextSize(size == L ? 2 : 1);
    tft.setTextColor(fg, bg);
    tft.logText(s, x, y);
}
static int luma(uint16_t c) { return (c >> 11) * 2 * 30 + ((c >> 5) & 63) * 59 + (c & 31) * 2 * 11; }
Colors colors() {
    Colors c;
    c.bg = bruceConfig.bgColor;
    c.accent = bruceConfig.priColor;
    bool darkBg = luma(c.bg) < 3150;
    c.text = darkBg ? 0xFFFF : 0x0000;
    c.dim = blend(c.bg, c.text, 140);
    c.panel = blend(c.bg, c.text, 32);
    c.onAccent = luma(c.accent) > 3150 ? 0x0000 : 0xFFFF;
    c.soft = blend(c.bg, c.accent, 46);
    c.line = blend(c.bg, c.text, 64);
    c.bad = 0xF9A6;
    return c;
}
#endif

void pixels(int x, int y, int w, const uint16_t *colors) {
    uint16_t row[W];
    for (int i = 0; i < w; i++) row[i] = swap16(colors[i]);
    pushRow(x, y, w, 1, row);
}

void box(int x, int y, int w, int h, int r, uint16_t inside, uint16_t outline, uint16_t outside) {
    // Middle part first, then the rows with corners
    fill(x, y + r, 1, h - 2 * r, outline);
    fill(x + w - 1, y + r, 1, h - 2 * r, outline);
    fill(x + 1, y + r, w - 2, h - 2 * r, inside);
    uint16_t row[W];
    for (int j = 0; j < r; j++) {
        for (int i = 0; i < w; i++) row[i] = j ? inside : outline;
        for (int i = 0; i < r; i++) {
            float dx = r - i - 0.5f, dy = r - j - 0.5f, d = sqrtf(dx * dx + dy * dy);
            float in = r - 0.5f - d;    // > 0.5: well inside of the outline
            float out = d - (r - 0.5f); // > 0.5: well outside
            auto part = [](float v) { return (uint8_t)(std::min(1.0f, std::max(0.0f, v)) * 255); };
            uint16_t c = in > 0 ? blend(outline, inside, part(in)) : blend(outline, outside, part(out));
            row[i] = row[w - 1 - i] = c;
        }
        pixels(x, y + j, w, row);
        pixels(x, y + h - 1 - j, w, row);
    }
}

void textMarked(int x, int y, const char *s, int cells, Size size, uint16_t fg, uint16_t bg, int from, int to) {
    uint16_t colors[W / 6];
    std::fill(colors, colors + W / 6, fg);
    textCells(x, y, s, cells, size, colors, bg, from, to);
}

void textCells(int x, int y, const char *s, int cells, Size size, const uint16_t *fg, uint16_t bg, int from, int to) {
    const int cw = cellW(size), ch = cellH(size);
    if (x < 0 || cells < 1) return;
    if (x + cells * cw > W) cells = (W - x) / cw;
    if (cells < 1) return;

    uint16_t lut[5], lutColor = 0;
    auto setColor = [&](uint16_t c) {
        lutColor = c;
        for (int i = 0; i < 5; i++) lut[i] = swap16(i == 0 ? bg : i == 4 ? c : blend(bg, c, i * 64));
    };
    setColor(fg[0]);

    const uint8_t *glyphs[W / 6];
    size_t len = strlen(s), i = 0;
    for (int c = 0; c < cells; c++) glyphs[c] = font5x7::glyph(i < len ? utf8::next(s, len, i) : ' ');

    // Identical pixel rows are sent together: L doubles every row.
    const int rep = size == L ? 2 : 1;
    uint16_t row[W * 2];
    const int w = cells * cw;
    for (int py = 0; py < ch; py += rep) {
        uint16_t *p = row;
        for (int c = 0; c < cells; c++) {
            if (fg[c] != lutColor) setColor(fg[c]);
            bool inv = c >= from && c < to;
            for (int px = 0; px < cw; px++) {
                uint8_t v = coverage(glyphs[c], px, py, size);
                *p++ = lut[inv ? 4 - v : v];
            }
        }
        if (rep == 2) memcpy(row + w, row, w * sizeof(uint16_t));
        pushRow(x, y + py, w, rep, row);
    }
    remoteText(x, y, s, size, fg[0], bg);
}

void text(int x, int y, const char *s, int cells, Size size, uint16_t fg, uint16_t bg) {
    textMarked(x, y, s, cells, size, fg, bg, 0, 0);
}
int width(const char *s, Size size) { return (int)utf8::length(s) * cellW(size); }
int label(int x, int y, const char *s, Size size, uint16_t fg, uint16_t bg) {
    int n = (int)utf8::length(s);
    if (n) text(x, y, s, n, size, fg, bg);
    return n * cellW(size);
}
void centered(int y, const char *s, Size size, uint16_t fg, uint16_t bg) {
    int w = width(s, size);
    label(w >= W ? 0 : (W - w) / 2, y, s, size, fg, bg);
}

} // namespace gfx
