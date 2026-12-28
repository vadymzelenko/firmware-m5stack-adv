#include "icons.h"
#include "gfx.h"
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>

namespace gfx {

// M x y  move          L x y  line            Z  close
// C x y r  circle      A x y r from to  arc (degrees, clockwise from the right)
// R x y w h r  rounded rectangle              D x y  dot
static const char *const PATHS[] = {
    "",
    "C 6.5 17.5 3 C 17.5 15.5 3 M 9.5 17.5 L 9.5 6 L 20.5 3.5 L 20.5 15.5 M 9.5 10 L 20.5 7.5",
    "M 3 18 L 3 6 L 5 4 L 9 4 L 11.5 7 L 19 7 L 21 9 L 21 18 L 19 20 L 5 20 Z M 3 11 L 21 11",
    "R 4.5 3 15 18 2.5 M 8.5 8 L 15.5 8 M 8.5 12 L 15.5 12 M 8.5 16 L 12.5 16",
    "R 6.5 2.5 11 19 2.5 M 10.5 5 L 13.5 5 M 9.5 11.5 L 12 9 L 14.5 11.5 M 12 9 L 12 16.5",
    "D 12 18.5 A 12 18.5 5 225 315 A 12 18.5 9.5 225 315 A 12 18.5 14 225 315",
    "M 7 7.5 L 17 16.5 L 12 21 L 12 3 L 17 7.5 L 7 16.5",
    "M 12 10 L 12 21 M 8.5 21 L 15.5 21 C 12 8 2 A 12 8 5.5 135 225 A 12 8 5.5 -45 45 A 12 8 9.5 140 220 A 12 8 9.5 -40 40",
    "R 3 9 18 12 2.5 M 7 9 L 17 3.5 C 8.5 15 2.5 M 14 13 L 18 13 M 14 17 L 18 17",
    "R 7.5 9 9 13 2.5 C 12 13.5 1.6 D 12 18.5 A 12 9 4 220 320 A 12 9 7.5 220 320",
    "M 7 4.5 L 19 12 L 7 19.5 Z",
    "M 8 5 L 8 19 M 16 5 L 16 19",
    "C 12 12 9 M 12 6.5 L 12 12 L 16 14.5",
    "R 3.5 3.5 7 7 2 R 13.5 3.5 7 7 2 R 3.5 13.5 7 7 2 M 17 13.5 L 17 20.5 M 13.5 17 L 20.5 17",
    "R 7 7 10 10 1.5 M 10 3 L 10 7 M 14 3 L 14 7 M 10 17 L 10 21 M 14 17 L 14 21 M 3 10 L 7 10 M 3 14 L 7 14 M 17 10 L 21 10 M 17 14 L 21 14",
    "M 4 6.5 L 11 6.5 C 14 6.5 2.5 M 17 6.5 L 20 6.5 M 4 12 L 5.5 12 C 8.5 12 2.5 M 11.5 12 L 20 12 M 4 17.5 L 12.5 17.5 C 15.5 17.5 2.5 M 18.5 17.5 L 20 17.5",
    "M 8 6.5 L 2.5 12 L 8 17.5 M 16 6.5 L 21.5 12 L 16 17.5 M 13.8 4.5 L 10.2 19.5",
    "M 5 3 L 14 3 L 19 8 L 19 21 L 5 21 Z M 14 3 L 14 8 L 19 8",
    "M 5 3 L 14 3 L 19 8 L 19 21 L 5 21 Z M 14 3 L 14 8 L 19 8 M 8.5 13 L 15.5 13 M 8.5 17 L 13 17",
    "M 12 5 L 12 19 M 5 12 L 19 12",
    "M 5 21 L 5 3 L 14.5 3 L 19 7.5 L 19 21 Z M 9 6.5 L 9 9.5 M 12.5 6.5 L 12.5 9.5 M 15.5 8 L 15.5 9.5",
    "R 2 7 17 10 2 M 22 10.5 L 22 13.5",
    "R 3 3 12 12 2 M 9 15 L 9 19 L 11 21 L 19 21 L 21 19 L 21 11 L 19 9 L 15 9",
    "R 5 5 14 14 2 R 9 9 6 6 1 M 9 2 L 9 5 M 15 2 L 15 5 M 9 19 L 9 22 M 15 19 L 15 22 M 2 9 L 5 9 M 2 15 L 5 15 M 19 9 L 22 9 M 19 15 L 22 15",
    "M 6 5 L 16 12 L 6 19 Z M 19 5 L 19 19",
    "M 4 12.5 L 9.5 18 L 20 6.5",
    "M 12 3.5 L 21.5 20 L 2.5 20 Z M 12 9.5 L 12 14 D 12 17",
    "R 2.5 4 19 16 2.5 M 6.5 9 L 10 12 L 6.5 15 M 12 15.5 L 17 15.5",
};
static_assert(sizeof(PATHS) / sizeof(PATHS[0]) == (size_t)Icon::COUNT, "one path per icon");

namespace {

class Canvas {
public:
    Canvas(int size, float stroke) : _n(size), _k(size / 24.0f), _half(stroke / 2), _mask(new (std::nothrow) uint8_t[size * size]) {
        if (_mask) memset(_mask.get(), 0, size * size);
    }
    explicit operator bool() const { return (bool)_mask; }
    uint8_t at(int x, int y) const { return _mask[y * _n + x]; }

    void line(float x0, float y0, float x1, float y1) {
        x0 *= _k, y0 *= _k, x1 *= _k, y1 *= _k;
        float reach = _half + 1;
        int left = std::max(0, (int)floorf(fminf(x0, x1) - reach)), right = std::min(_n - 1, (int)ceilf(fmaxf(x0, x1) + reach));
        int top = std::max(0, (int)floorf(fminf(y0, y1) - reach)), bottom = std::min(_n - 1, (int)ceilf(fmaxf(y0, y1) + reach));
        float dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
        for (int y = top; y <= bottom; y++) {
            for (int x = left; x <= right; x++) {
                float px = x + 0.5f - x0, py = y + 0.5f - y0;
                float t = len2 > 0 ? (px * dx + py * dy) / len2 : 0;
                t = t < 0 ? 0 : t > 1 ? 1 : t;
                float ex = px - t * dx, ey = py - t * dy;
                float cover = _half + 0.5f - sqrtf(ex * ex + ey * ey);
                if (cover <= 0) continue;
                uint8_t v = cover >= 1 ? 255 : (uint8_t)(cover * 255);
                uint8_t &m = _mask[y * _n + x];
                if (v > m) m = v;
            }
        }
    }
    void arc(float cx, float cy, float r, float from, float to) {
        int steps = std::max(3, (int)(fabsf(to - from) * r * _k / 180) + 2);
        float px = 0, py = 0;
        for (int i = 0; i <= steps; i++) {
            float a = (from + (to - from) * i / steps) * (float)M_PI / 180;
            float x = cx + r * cosf(a), y = cy + r * sinf(a);
            if (i) line(px, py, x, y);
            px = x, py = y;
        }
    }

private:
    int _n;
    float _k, _half;
    std::unique_ptr<uint8_t[]> _mask;
};

void draw(Canvas &c, const char *p) {
    float x = 0, y = 0, sx = 0, sy = 0;
    auto num = [&p]() {
        char *end;
        float v = strtof(p, &end);
        p = end;
        return v;
    };
    while (*p) {
        char cmd = *p++;
        switch (cmd) {
            case 'M':
                sx = x = num();
                sy = y = num();
                break;
            case 'L': {
                float nx = num(), ny = num();
                c.line(x, y, nx, ny);
                x = nx, y = ny;
                break;
            }
            case 'Z': c.line(x, y, sx, sy); break;
            case 'D': {
                float dx = num(), dy = num();
                c.line(dx, dy, dx + 0.1f, dy);
                break;
            }
            case 'C': {
                float cx = num(), cy = num(), r = num();
                c.arc(cx, cy, r, 0, 360);
                break;
            }
            case 'A': {
                float cx = num(), cy = num(), r = num(), a = num(), b = num();
                c.arc(cx, cy, r, a, b);
                break;
            }
            case 'R': {
                float l = num(), t = num(), w = num(), h = num(), r = num(), right = l + w, b = t + h;
                c.line(l + r, t, right - r, t);
                c.line(right, t + r, right, b - r);
                c.line(right - r, b, l + r, b);
                c.line(l, b - r, l, t + r);
                c.arc(l + r, t + r, r, 180, 270);
                c.arc(right - r, t + r, r, 270, 360);
                c.arc(right - r, b - r, r, 0, 90);
                c.arc(l + r, b - r, r, 90, 180);
                break;
            }
            default: break;
        }
    }
}

} // namespace

void icon(int x, int y, int size, Icon which, uint16_t fg, uint16_t bg, int stroke) {
    if (which == Icon::None || which >= Icon::COUNT || size < 1 || size > W) return;
    Canvas c(size, stroke ? stroke / 10.0f : size < 18 ? 1.2f : size * 0.075f);
    if (!c) return;
    draw(c, PATHS[(int)which]);
    uint16_t row[W];
    for (int j = 0; j < size; j++) {
        for (int i = 0; i < size; i++) row[i] = blend(bg, fg, c.at(i, j));
        pixels(x, y + j, size, row);
    }
}

} // namespace gfx
