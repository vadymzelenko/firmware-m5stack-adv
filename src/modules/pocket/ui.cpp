#include "ui.h"
#include "logic/utf8.h"
#include <algorithm>
#include <cstdio>

namespace ui {

using namespace gfx;

bool cyrillic = false;

// ---------------------------------------------------------------- strings

std::string fileSize(uint64_t bytes) {
    char b[24];
    if (bytes < 1024) snprintf(b, sizeof(b), "%u B", (unsigned)bytes);
    else if (bytes < 1024 * 1024) snprintf(b, sizeof(b), "%u KB", (unsigned)((bytes + 1023) / 1024));
    else if (bytes < 1024ull * 1024 * 1024) snprintf(b, sizeof(b), "%.1f MB", bytes / 1048576.0);
    else snprintf(b, sizeof(b), "%.1f GB", bytes / 1073741824.0);
    return b;
}

std::string ellipsis(const std::string &s, size_t cells) {
    if (utf8::length(s.data(), s.size()) <= cells || cells < 2) return s;
    return s.substr(0, utf8::offsetOf(s.data(), s.size(), cells - 1)) + "\u2026";
}

std::vector<std::string> wrap(const std::string &s, size_t cells, size_t maxLines) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos < s.size() && out.size() < maxLines) {
        size_t end = pos + utf8::offsetOf(s.data() + pos, s.size() - pos, cells);
        size_t nl = s.find('\n', pos), nextPos = end;
        if (nl != std::string::npos && nl <= end) {
            end = nl;
            nextPos = nl + 1;
        } else if (end < s.size()) {
            size_t sp = s.rfind(' ', end);
            if (sp != std::string::npos && sp > pos) {
                end = sp;
                nextPos = sp + 1;
            }
        }
        out.push_back(s.substr(pos, end - pos));
        pos = nextPos;
    }
    return out;
}

std::string typed(const kbd::Event &ev) {
    if (ev.code != kbd::Char || ev.has(kbd::CTRL | kbd::ALT | kbd::OPT_KEY)) return "";
    if (!cyrillic) return ev.has(kbd::FN) ? "" : std::string(1, ev.ch);

    static const char keys[] = "qwertyuiop[]asdfghjkl;'zxcvbnm,.";
    static const char *lower = "йцукенгшщзхъфывапролджэячсмитьбю";
    static const char *upper = "ЙЦУКЕНГШЩЗХЪФЫВАПРОЛДЖЭЯЧСМИТЬБЮ";
    // Fn adds the letters that have no key of their own: ё and the Ukrainian ones.
    static const char extraKeys[] = "tus]'";
    static const char *extraLower = "ёґіїє";
    static const char *extraUpper = "ЁҐІЇЄ";

    bool letterUpper = ev.has(kbd::SHIFT_KEY);
    if (ev.base >= 'a' && ev.base <= 'z') letterUpper = ev.ch != ev.base; // honours Caps
    const char *set = ev.has(kbd::FN) ? extraKeys : keys;
    if (const char *p = ev.base ? strchr(set, ev.base) : nullptr) {
        const char *from = ev.has(kbd::FN) ? (letterUpper ? extraUpper : extraLower) : (letterUpper ? upper : lower);
        return std::string(from + (p - set) * 2, 2); // every Cyrillic letter takes two bytes
    }
    if (ev.has(kbd::FN)) return "";
    if (ev.base == '/') return ev.has(kbd::SHIFT_KEY) ? "," : ".";
    return std::string(1, ev.ch);
}

// ---------------------------------------------------------------- frame

void header(const std::string &title, const std::string &right) {
    Colors c = colors();
    int rw = (int)utf8::length(right.c_str()) * 6;
    int cells = (W - 8 - (rw ? rw + 6 : 0)) / 9;
    fill(0, 0, W, 2, c.panel);
    fill(0, 14, W, HEADER_H - 14, c.panel);
    fill(0, 2, 4, 12, c.panel);
    text(4, 2, ellipsis(title, cells).c_str(), cells, M, c.text, c.panel);
    int x = 4 + cells * 9;
    fill(x, 2, W - x, 12, c.panel);
    if (rw) label(W - rw - 4, 4, right.c_str(), S, c.accent, c.panel);
    fill(0, HEADER_H, W, 1, c.accent);
}

void footer(const char *hints) {
    Colors c = colors();
    fill(0, H - FOOTER_H, W, 2, c.bg);
    fill(0, H - 1, W, 1, c.bg);
    fill(0, H - FOOTER_H + 2, 3, 8, c.bg);
    text(3, H - FOOTER_H + 2, hints, 39, S, c.dim, c.bg);
}

void clearBody() { fill(0, BODY_Y, W, H - BODY_Y - FOOTER_H, colors().bg); }

static void drawIcon(int x, int y, char icon, uint16_t fg, uint16_t bg) {
    switch (icon) {
        case 'd':
            fill(x, y + 1, 4, 2, fg);
            fill(x, y + 3, 10, 7, fg);
            break;
        case 'f':
        case 't':
            frame(x + 1, y, 8, 11, fg);
            if (icon == 't')
                for (int i = 0; i < 3; i++) fill(x + 3, y + 3 + i * 2, 4, 1, fg);
            break;
        case 'm':
            fill(x + 3, y, 1, 9, fg);
            fill(x + 8, y, 1, 8, fg);
            fill(x + 3, y, 6, 2, fg);
            fill(x + 1, y + 8, 3, 2, fg);
            fill(x + 6, y + 7, 3, 2, fg);
            break;
        case '>': triangle(x + 1, y, x + 1, y + 10, x + 9, y + 5, fg); break;
        case '+':
            fill(x + 1, y + 4, 9, 2, fg);
            fill(x + 4, y + 1, 2, 9, fg);
            break;
        default: break;
    }
    (void)bg;
}

// ---------------------------------------------------------------- list

void List::setCount(size_t count) {
    _count = count;
    if (selected >= _count) selected = _count ? _count - 1 : 0;
    _drawnTop = (size_t)-1;
}

bool List::handle(const kbd::Event &ev) {
    if (!_count) return false;
    size_t before = selected;
    bool page = ev.has(kbd::CTRL | kbd::ALT);
    switch (ev.nav()) {
        case kbd::Up:
            if (page) selected = 0;
            else if (selected) selected--;
            else if (!ev.has(kbd::REPEAT)) selected = _count - 1; // wrap only on a fresh press
            break;
        case kbd::Down:
            if (page) selected = _count - 1;
            else if (selected + 1 < _count) selected++;
            else if (!ev.has(kbd::REPEAT)) selected = 0;
            break;
        case kbd::Left: selected = selected > (size_t)LIST_ROWS ? selected - LIST_ROWS : 0; break;
        case kbd::Right: selected = std::min(selected + LIST_ROWS, _count - 1); break;
        default: return false;
    }
    if (selected != before) draw(false);
    return true;
}

void List::drawRow(int line, bool sel) {
    Colors c = colors();
    size_t index = _top + line;
    int y = BODY_Y + line * ROW_H;
    if (index >= _count) {
        fill(0, y, W, ROW_H, c.bg);
        return;
    }
    Row row;
    _provider(index, row);
    uint16_t bg = sel ? c.accent : c.bg;
    uint16_t fg = sel ? c.onAccent : row.marked ? c.accent : row.icon == '+' ? c.dim : c.text;
    int x = 3;
    fill(0, y, W - 4, 2, bg);
    fill(0, y + ROW_H - 1, W - 4, 1, bg);
    if (row.icon) {
        fill(0, y + 2, x + 13, 12, bg);
        drawIcon(x, y + 2, row.icon, sel ? c.onAccent : c.accent, bg);
        x += 13;
    } else fill(0, y + 2, x, 12, bg);
    int rightW = (int)utf8::length(row.right.c_str()) * 6;
    int cells = (W - 6 - x - (rightW ? rightW + 4 : 0)) / 9;
    std::string s = row.text;
    size_t len = utf8::length(s.c_str());
    if (len > (size_t)cells) {
        if (sel && _shift) {
            size_t from = std::min((size_t)_shift, len - cells);
            s = s.substr(utf8::offsetOf(s.data(), s.size(), from));
        } else s = ellipsis(s, cells);
    }
    text(x, y + 2, s.c_str(), cells, M, fg, bg);
    int end = x + cells * 9;
    fill(end, y + 2, W - 4 - end, 12, bg);
    if (rightW) label(W - 7 - rightW, y + 4, row.right.c_str(), S, sel ? c.onAccent : c.dim, bg);
}

void List::draw(bool all) {
    Colors c = colors();
    if (selected < _top) _top = selected;
    if (selected >= _top + LIST_ROWS) _top = selected - LIST_ROWS + 1;
    if (_top && _top + LIST_ROWS > _count) _top = _count > (size_t)LIST_ROWS ? _count - LIST_ROWS : 0;
    _shift = 0;
    _selectedAt = millis();
    if (all || _top != _drawnTop) {
        for (int i = 0; i < LIST_ROWS; i++) drawRow(i, _top + i == selected);
        fill(0, BODY_Y + LIST_ROWS * ROW_H, W, H - FOOTER_H - BODY_Y - LIST_ROWS * ROW_H, c.bg);
    } else if (_drawnSel != selected) {
        if (_drawnSel >= _top && _drawnSel < _top + LIST_ROWS) drawRow(_drawnSel - _top, false);
        drawRow(selected - _top, true);
    }
    _drawnTop = _top;
    _drawnSel = selected;
    // scroll bar
    int trackH = LIST_ROWS * ROW_H;
    fill(W - 4, BODY_Y, 4, trackH, c.bg);
    if (_count > (size_t)LIST_ROWS) {
        int h = std::max<int>(8, trackH * LIST_ROWS / _count);
        int y = (int)((uint64_t)(trackH - h) * _top / (_count - LIST_ROWS));
        fill(W - 3, BODY_Y + y, 2, h, c.accent);
    }
}

void List::animate() {
    if (!_count || _drawnSel != selected) return;
    uint32_t now = millis();
    if (now - _selectedAt < 900 || now - _lastStep < 220) return;
    _lastStep = now;
    Row row;
    _provider(selected, row);
    int x = row.icon ? 16 : 3, rightW = (int)utf8::length(row.right.c_str()) * 6;
    int cells = (W - 6 - x - (rightW ? rightW + 4 : 0)) / 9;
    int extra = (int)utf8::length(row.text.c_str()) - cells;
    if (extra <= 0) return;
    if (++_shift > extra + 4) { // rest a moment at the end, then start over
        _shift = 0;
        _selectedAt = now;
    }
    if (_shift <= extra) drawRow(selected - _top, true);
}

// ---------------------------------------------------------------- dialogs

std::function<bool()> onWait;

kbd::Event waitKey() {
    kbd::Event ev;
    while (!kbd::read(ev, 50)) {
        if (onWait && onWait()) {
            ev.code = kbd::Esc;
            break;
        }
    }
    return ev;
}

static void box(int x, int y, int w, int h) {
    Colors c = colors();
    fill(x, y, w, h, c.bg);
    frame(x, y, w, h, c.accent);
    frame(x + 1, y + 1, w - 2, h - 2, c.panel);
}

int menu(const std::string &title, const std::vector<std::string> &items, int selected) {
    Colors c = colors();
    const int rows = std::min<int>(items.size(), 7);
    const int w = 190, h = 17 + rows * 15 + 3, x = (W - w) / 2, y = (H - h) / 2;
    const int cells = (w - 12) / 9;
    box(x, y, w, h);
    fill(x + 2, y + 2, w - 4, 14, c.panel);
    text(x + 6, y + 3, ellipsis(title, cells).c_str(), cells, M, c.accent, c.panel);
    int top = 0;
    if (selected < 0 || selected >= (int)items.size()) selected = 0;
    while (true) {
        if (selected < top) top = selected;
        if (selected >= top + rows) top = selected - rows + 1;
        for (int i = 0; i < rows; i++) {
            bool sel = top + i == selected;
            uint16_t bg = sel ? c.accent : c.bg;
            int ry = y + 17 + i * 15;
            fill(x + 2, ry, w - 4, 2, bg);
            fill(x + 2, ry + 14, w - 4, 1, bg);
            fill(x + 2, ry + 2, 4, 12, bg);
            text(x + 6, ry + 2, items[top + i].c_str(), cells, M, sel ? c.onAccent : c.text, bg);
            fill(x + 6 + cells * 9, ry + 2, w - 8 - cells * 9, 12, bg);
            if (i == 0 && top > 0) label(x + w - 9, ry + 3, "^", S, c.dim, bg);
            if (i == rows - 1 && top + rows < (int)items.size()) label(x + w - 9, ry + 3, "v", S, c.dim, bg);
        }
        kbd::Event ev = waitKey();
        switch (ev.nav()) {
            case kbd::Up: selected = selected ? selected - 1 : (int)items.size() - 1; break;
            case kbd::Down: selected = (selected + 1) % (int)items.size(); break;
            case kbd::Enter: return selected;
            case kbd::Esc:
            case kbd::Backspace: return -1;
            case kbd::Char:
                if (ev.base >= '1' && ev.base < '1' + (int)std::min<size_t>(items.size(), 9)) return ev.base - '1';
                break;
            default: break;
        }
    }
}

bool confirm(const std::string &question, const std::string &detail, const char *yes) {
    Colors c = colors();
    const int w = 216, x = (W - w) / 2, h = 96, y = (H - h) / 2;
    box(x, y, w, h);
    int ty = y + 7;
    for (auto &l : wrap(question, 22, 2)) {
        label(x + 8, ty, l.c_str(), M, c.text, c.bg);
        ty += 14;
    }
    for (auto &l : wrap(detail, 33, 2)) {
        label(x + 8, ty + 2, l.c_str(), S, c.dim, c.bg);
        ty += 10;
    }
    bool sel = false;
    kbd::flush();
    while (true) {
        const int bw = 94, by = y + h - 25;
        const char *names[2] = {"Cancel", yes};
        for (int i = 0; i < 2; i++) {
            bool on = (i == 1) == sel;
            int bx = x + 8 + i * (bw + 12);
            uint16_t bg = on ? (i ? 0xE8E4 : c.accent) : c.panel;
            uint16_t fg = on ? (i ? 0xFFFF : c.onAccent) : c.text;
            fill(bx, by, bw, 18, bg);
            label(bx + (bw - width(names[i], M)) / 2, by + 3, names[i], M, fg, bg);
        }
        kbd::Event ev = waitKey();
        if (ev.has(kbd::REPEAT)) continue;
        switch (ev.nav()) {
            case kbd::Left:
            case kbd::Right:
            case kbd::Up:
            case kbd::Down:
            case kbd::Tab: sel = !sel; break;
            case kbd::Enter: return sel;
            case kbd::Esc:
            case kbd::Backspace: return false;
            case kbd::Char:
                if (ev.base == 'y') return true;
                if (ev.base == 'n') return false;
                break;
            default: break;
        }
    }
}

bool prompt(const std::string &title, std::string &value, size_t maxBytes) {
    Colors c = colors();
    const int w = 228, x = (W - w) / 2, h = 62, y = (H - h) / 2, cells = 23;
    std::string v = value;
    size_t cur = v.size(); // byte offset
    // Editing a file name starts in front of the extension.
    size_t dot = v.rfind('.');
    if (dot != std::string::npos && dot > 0 && v.size() - dot <= 5) cur = dot;
    box(x, y, w, h);
    label(x + 8, y + 6, ellipsis(title, 22).c_str(), M, c.accent, c.bg);
    label(x + 8, y + h - 12, "Enter=OK  Esc=Cancel  Opt=EN/RU", S, c.dim, c.bg);
    while (true) {
        size_t col = utf8::length(v.data(), cur);
        size_t from = col >= (size_t)cells ? col - cells + 1 : 0;
        size_t off = utf8::offsetOf(v.data(), v.size(), from);
        textMarked(x + 10, y + 26, v.c_str() + off, cells, M, c.text, c.panel, col - from, col - from + 1);
        label(x + w - 18, y + 8, cyrillic ? "RU" : "EN", S, c.accent, c.bg);
        kbd::Event ev = waitKey();
        auto back = [&] {
            size_t p = cur;
            while (p && utf8::isContinuation(v[--p])) {}
            return p;
        };
        auto forward = [&] {
            size_t p = cur;
            if (p < v.size()) utf8::next(v.data(), v.size(), p);
            return p;
        };
        switch (ev.code) {
            case kbd::Enter:
                value = v;
                return true;
            case kbd::Esc: return false;
            case kbd::Opt: cyrillic = !cyrillic; break;
            case kbd::Left: cur = back(); break;
            case kbd::Right: cur = forward(); break;
            case kbd::Up: cur = 0; break;
            case kbd::Down: cur = v.size(); break;
            case kbd::Backspace: {
                if (ev.has(kbd::FN)) v.erase(cur, forward() - cur);
                else {
                    size_t p = back();
                    v.erase(p, cur - p);
                    cur = p;
                }
                break;
            }
            case kbd::Char: {
                std::string t = typed(ev);
                if (!t.empty() && v.size() + t.size() <= maxBytes) {
                    v.insert(cur, t);
                    cur += t.size();
                }
                break;
            }
            default: break;
        }
    }
}

void message(const std::string &txt, uint32_t timeoutMs) {
    Colors c = colors();
    auto lines = wrap(txt, 22, 5);
    int h = 16 + (int)lines.size() * 14, w = 216, x = (W - w) / 2, y = (H - h) / 2;
    box(x, y, w, h);
    for (size_t i = 0; i < lines.size(); i++) centered(y + 9 + i * 14, lines[i].c_str(), M, c.text, c.bg);
    kbd::flush();
    kbd::Event ev;
    if (timeoutMs) kbd::read(ev, timeoutMs);
    else waitKey();
}

static bool progressShown = false;
static uint32_t progressAt = 0;
void progressReset() {
    progressShown = false;
    progressAt = 0;
}

bool progress(const std::string &title, const std::string &detail, int percent) {
    kbd::Event ev;
    while (kbd::read(ev, 0))
        if (ev.code == kbd::Esc) return false;
    uint32_t now = millis();
    if (progressShown && now - progressAt < 100) return true; // drawing must not slow the job down
    progressAt = now;
    Colors c = colors();
    const int w = 216, h = 66, x = (W - w) / 2, y = (H - h) / 2;
    if (!progressShown) {
        box(x, y, w, h);
        label(x + 8, y + h - 12, "Esc = stop", S, c.dim, c.bg);
        progressShown = true;
    }
    text(x + 8, y + 7, ellipsis(title, 22).c_str(), 22, M, c.text, c.bg);
    text(x + 8, y + 23, ellipsis(detail, 33).c_str(), 33, S, c.dim, c.bg);
    if (percent >= 0) {
        int bw = w - 16, on = bw * std::min(percent, 100) / 100;
        fill(x + 8, y + 37, on, 10, c.accent);
        fill(x + 8 + on, y + 37, bw - on, 10, c.panel);
    }
    return true;
}

} // namespace ui
