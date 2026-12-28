#include "shell.h"
#include "logic/utf8.h"
#include "music.h"
#include "ui.h"
#include <algorithm>

using namespace gfx;

namespace shell {

namespace {
std::vector<App> apps;
std::vector<Window> open_;
std::string target;
volatile bool pending = false;
bool locked = false;
bool viaAlt = false; // the switcher was asked for with Alt + Tab, not from the desktop
std::string current = DESKTOP; // last app that was started: selected on the desktop
std::string front = DESKTOP;   // what is on the screen now
} // namespace

void setApps(std::vector<App> list) { apps = std::move(list); }

const App *app(const std::string &id) {
    for (const App &a : apps)
        if (a.id == id) return &a;
    return nullptr;
}

// ---------------------------------------------------------------- windows

void opened(const char *id, const std::string &title) {
    closed(id);
    open_.insert(open_.begin(), Window{id, title});
}
void closed(const char *id) {
    open_.erase(std::remove_if(open_.begin(), open_.end(), [id](const Window &w) { return w.id == id; }), open_.end());
}
const std::vector<Window> &windows() { return open_; }

void leaveTo(const std::string &id) {
    target = id;
    pending = true;
}
bool leaving() { return pending; }
void lockKeys(bool on) { locked = on; }
bool takeTarget(std::string &id) {
    if (!pending) return false;
    id = target;
    pending = false;
    if (app(id)) current = front = id;
    return true;
}

// ---------------------------------------------------------------- global keys

bool globalKey(const kbd::Event &ev) {
    if (locked || !ev.has(kbd::ALT)) return false;
    bool repeat = ev.has(kbd::REPEAT);
    if (ev.code == kbd::Tab) {
        if (!repeat) {
            viaAlt = true;
            leaveTo(WINDOWS);
        }
        return true;
    }
    if (ev.code == kbd::Esc) {
        leaveTo(DESKTOP);
        return true;
    }
    switch (ev.nav()) {
        case kbd::Up: music::request(music::Request::Louder); return true;
        case kbd::Down: music::request(music::Request::Quieter); return true;
        case kbd::Left:
            if (!repeat) music::request(music::Request::Previous);
            return true;
        case kbd::Right:
            if (!repeat) music::request(music::Request::Next);
            return true;
        case kbd::Char: break;
        default: return false;
    }
    if (repeat) return true;
    if (ev.base == ' ') {
        music::request(music::Request::Toggle);
        return true;
    }
    static const struct {
        char key;
        const char *id;
    } quick[] = {{'m', "music"}, {'f', "files"}, {'n', "notes"}, {'c', "code"}, {'p', "phone"}, {'s', "settings"}, {'d', DESKTOP}};
    for (auto &q : quick) {
        if (ev.base != q.key) continue;
        if (!*q.id || app(q.id)) leaveTo(q.id);
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- status bar

namespace {

struct Status {
    std::string title, clock;
    int battery = -1;
    bool charging = false, sd = false, wifi = false, playing = false, loaded = false;
    bool operator==(const Status &o) const {
        return title == o.title && clock == o.clock && battery == o.battery && charging == o.charging && sd == o.sd &&
               wifi == o.wifi && playing == o.playing && loaded == o.loaded;
    }
};
Status shown;

void draw(const Status &s) {
    shown = s;
    Colors c = colors();
    const int h = ui::HEADER_H;
    fill(0, 0, W, 2, c.panel);
    fill(0, 14, W, h - 14, c.panel);
    fill(0, 2, 5, 12, c.panel);
    int left = 5 + label(5, 2, s.title.c_str(), M, c.text, c.panel);
    int x = W - 3;
    // Battery: outline, level inside
    if (s.battery >= 0) {
        uint16_t col = s.battery < 16 && !s.charging ? c.bad : s.charging ? c.accent : c.text;
        x -= 21;
        fill(x, 2, W - x, 12, c.panel);
        box(x, 4, 18, 9, 2, c.panel, col, c.panel);
        fill(x + 18, 7, 2, 3, col);
        fill(x + 2, 6, std::max(1, 14 * s.battery / 100), 5, col);
        std::string n = std::to_string(s.battery) + "%";
        int w = (int)n.size() * 6;
        fill(x - 4, 2, 4, 12, c.panel);
        x -= 3 + w;
        fill(x, 2, w, 2, c.panel);
        fill(x, 12, w, 2, c.panel);
        label(x, 4, n.c_str(), S, c.dim, c.panel);
    }
    if (!s.clock.empty()) {
        int w = (int)s.clock.size() * 6;
        x -= 7;
        fill(x, 2, 7, 12, c.panel);
        x -= w;
        fill(x, 2, w, 2, c.panel);
        fill(x, 12, w, 2, c.panel);
        label(x, 4, s.clock.c_str(), S, c.text, c.panel);
    }
    auto mark = [&](bool on, Icon i, uint16_t col) {
        if (!on) return;
        x -= 16;
        fill(x, 2, 16, 12, c.panel);
        icon(x + 2, 2, 12, i, col, c.panel);
    };
    mark(s.sd, Icon::Card, c.dim);
    mark(s.wifi, Icon::Wifi, c.accent);
    mark(s.loaded, s.playing ? Icon::Music : Icon::Pause, s.playing ? c.accent : c.dim);
    if (x > left) fill(left, 2, x - left, 12, c.panel);
    fill(0, h, W, 1, c.accent);
}

Status status(const std::string &title) {
    Status s;
    s.title = title;
    s.clock = plat::clockText();
    s.battery = plat::batteryPercent();
    s.charging = plat::charging();
    s.sd = plat::sdPresent();
    s.wifi = plat::wifiOn();
    s.loaded = music::active();
    s.playing = s.loaded && music::now().audio.state == audio::State::Playing;
    return s;
}

} // namespace

void statusBar(const std::string &title) { draw(status(title)); }
void updateStatusBar() {
    Status s = status(shown.title);
    if (!(s == shown)) draw(s);
}

// ---------------------------------------------------------------- desktop

namespace {

constexpr int COLS = 4, ROWS = 2, CELL_W = 58, CELL_H = 51, GRID_X = 2, GRID_Y = ui::BODY_Y + 1, BAR_Y = H - 14;

struct Desk {
    int selected = 0, top = 0; // top: first visible row
    uint32_t change = (uint32_t)-1, second = (uint32_t)-1;
    std::string track;

    void cell(int i) {
        int row = i / COLS - top;
        if (row < 0 || row >= ROWS) return;
        Colors c = colors();
        int x = GRID_X + i % COLS * CELL_W, y = GRID_Y + row * CELL_H;
        if (i >= (int)apps.size()) {
            fill(x, y, CELL_W, CELL_H, c.bg);
            return;
        }
        const App &a = apps[i];
        bool on = i == selected;
        uint16_t bg = on ? c.soft : c.bg;
        fill(x, y, CELL_W, 1, c.bg);
        fill(x, y + CELL_H - 1, CELL_W, 1, c.bg);
        fill(x, y, 1, CELL_H, c.bg);
        fill(x + CELL_W - 1, y, 1, CELL_H, c.bg);
        box(x + 1, y + 1, CELL_W - 2, CELL_H - 2, 8, bg, on ? c.accent : c.bg, c.bg);
        icon(x + (CELL_W - 30) / 2, y + 5, 30, a.icon, on ? c.accent : c.text, bg);
        int w = width(a.name.c_str(), S);
        label(x + (CELL_W - w) / 2, y + 38, a.name.c_str(), S, on ? c.text : c.dim, bg);
        bool running = std::any_of(open_.begin(), open_.end(), [&](const Window &o) { return o.id == a.id; });
        if (running) circleFill(x + CELL_W - 8, y + 8, 2, c.accent);
    }
    int rows() const { return ((int)apps.size() + COLS - 1) / COLS; }
    void grid() {
        for (int i = top * COLS; i < (top + ROWS) * COLS; i++) cell(i);
        Colors c = colors();
        int h = ROWS * CELL_H;
        fill(W - 6, GRID_Y, 6, h, c.bg);
        fill(0, GRID_Y - 1, W, 1, c.bg);
        fill(0, GRID_Y, GRID_X, h, c.bg);
        if (rows() > ROWS) { // dots: one per page
            int pages = rows() - ROWS + 1, y = GRID_Y + h / 2 - pages * 4;
            for (int i = 0; i < pages; i++) circleFill(W - 4, y + i * 8 + 4, 1, i == top ? c.accent : c.line);
        }
    }
    void select(int i) {
        if (i == selected || i < 0 || i >= (int)apps.size()) return;
        int before = selected, row = i / COLS, t = top;
        selected = i;
        if (row < t) t = row;
        if (row >= t + ROWS) t = row - ROWS + 1;
        if (t != top) {
            top = t;
            grid();
            return;
        }
        cell(before);
        cell(i);
    }
    // Mini player, or a hint
    void bar(bool force) {
        Colors c = colors();
        if (!music::active()) {
            if (!force && change == (uint32_t)-1) return;
            change = (uint32_t)-1;
            fill(0, BAR_Y - 2, W, H - BAR_Y + 2, c.bg);
            label(6, BAR_Y + 3, open_.empty() ? "Enter=open   Alt+Tab=windows" : "Enter=open   Tab=windows   Bksp=close", S, c.dim, c.bg);
            return;
        }
        music::Now n = music::now();
        uint32_t s = n.audio.positionMs / 1000;
        if (force || n.changes != change) {
            change = n.changes;
            track = Playlist::title(music::path());
            fill(0, BAR_Y - 2, W, H - BAR_Y + 2, c.bg);
            icon(5, BAR_Y, 12, Icon::Music, c.accent, c.bg);
            text(21, BAR_Y + 2, ui::ellipsis(track, 24).c_str(), 24, S, c.text, c.bg);
        } else if (s == second) return;
        second = s;
        const int x = 172, w = 62, y = BAR_Y + 5;
        int on = n.audio.durationMs ? (int)((uint64_t)w * std::min(n.audio.positionMs, n.audio.durationMs) / n.audio.durationMs) : 0;
        fill(x, y, on, 3, c.accent);
        fill(x + on, y, w - on, 3, c.panel);
    }
    void all() {
        clear(colors().bg);
        statusBar("Bruce");
        grid();
        bar(true);
    }
};

} // namespace

std::string desktop() {
    kbd::Capture capture;
    if (apps.empty()) return DESKTOP;
    Desk d;
    front = DESKTOP;
    for (size_t i = 0; i < apps.size(); i++)
        if (apps[i].id == current) d.selected = (int)i;
    d.top = std::max(0, std::min(d.selected / COLS, d.rows() - ROWS));
    d.all();
    while (true) {
        kbd::Event ev;
        if (!kbd::read(ev, 250)) {
            if (ui::onWait && ui::onWait()) return DESKTOP;
            updateStatusBar();
            d.bar(false);
            continue;
        }
        int n = (int)apps.size(), s = d.selected;
        switch (ev.nav()) {
            case kbd::Leave: return DESKTOP; // the caller takes the target
            case kbd::Left: d.select((s + n - 1) % n); break;
            case kbd::Right: d.select((s + 1) % n); break;
            case kbd::Up:
                if (s >= COLS) d.select(s - COLS);
                else if (!ev.has(kbd::REPEAT)) d.select(std::min(n - 1, (d.rows() - 1) * COLS + s));
                break;
            case kbd::Down:
                if (s / COLS < d.rows() - 1) d.select(std::min(n - 1, s + COLS));
                else if (!ev.has(kbd::REPEAT)) d.select(s % COLS);
                break;
            case kbd::Enter: return front = current = apps[s].id;
            case kbd::Tab: return WINDOWS;
            case kbd::Backspace:
                if (apps[s].close && !ev.has(kbd::REPEAT)) {
                    apps[s].close();
                    closed(apps[s].id.c_str());
                    d.cell(s);
                    d.bar(true);
                    updateStatusBar();
                }
                break;
            case kbd::Char:
                if (ev.base == ' ' && music::active()) music::toggle();
                for (int i = 1; i <= n; i++) {
                    int k = (s + i) % n;
                    if ((apps[k].name[0] | 32) != ev.base) continue;
                    d.select(k);
                    break;
                }
                break;
            default: break;
        }
        d.bar(false);
        updateStatusBar();
    }
}

// ---------------------------------------------------------------- windows

std::string windowSwitcher() {
    kbd::Capture capture;
    Colors c = colors();
    constexpr int CARD_W = 74, CARD_H = 84, GAP = 4, Y = ui::BODY_Y + 8, SHOWN = 3, X = (W - SHOWN * CARD_W - (SHOWN - 1) * GAP) / 2;
    // Alt still down: a quick Alt+Tab goes straight to the previous window
    bool holding = viaAlt;
    viaAlt = false;
    // The window that was just left is first in the list, so the second one is wanted
    bool wasFront = !open_.empty() && open_[0].id == front;
    int selected = wasFront && open_.size() > 1 ? 1 : 0, top = 0;
    const bool other = !open_.empty() && !(wasFront && open_.size() == 1); // something to change to
    clear(c.bg);
    auto card = [&](int i, int x) {
        const Window &w = open_[i];
        const App *a = app(w.id);
        bool on = i == selected;
        uint16_t bg = on ? c.soft : c.bg;
        box(x, Y, CARD_W, CARD_H, 9, bg, on ? c.accent : c.line, c.bg);
        icon(x + (CARD_W - 34) / 2, Y + 9, 34, a ? a->icon : Icon::File, on ? c.accent : c.text, bg);
        std::string name = a ? a->name : w.id;
        label(x + (CARD_W - width(name.c_str(), S)) / 2, Y + 49, name.c_str(), S, on ? c.text : c.dim, bg);
        std::string title = w.id == "music" ? Playlist::title(music::path()) : w.title;
        auto lines = ui::wrap(title, 11, 2);
        for (size_t l = 0; l < lines.size(); l++) {
            std::string s = l == 1 && title.size() > lines[0].size() + lines[1].size() + 1 ? ui::ellipsis(lines[1] + "  ", 11) : lines[l];
            label(x + (CARD_W - width(s.c_str(), S)) / 2, Y + 62 + (int)l * 9, s.c_str(), S, c.dim, bg);
        }
    };
    auto all = [&]() {
        statusBar("Windows");
        fill(0, ui::BODY_Y, W, H - ui::BODY_Y - ui::FOOTER_H, c.bg);
        ui::footer(open_.empty() ? "Esc=desktop" : "Enter=open  Bksp=close  Esc=desktop");
        if (open_.empty()) {
            icon(W / 2 - 20, 34, 40, Icon::Windows, c.line, c.bg);
            centered(84, "No open windows", M, c.dim, c.bg);
            return;
        }
        if (selected < top) top = selected;
        if (selected >= top + SHOWN) top = selected - SHOWN + 1;
        for (int i = 0; i < SHOWN && top + i < (int)open_.size(); i++) card(top + i, X + i * (CARD_W + GAP));
        if (top) label(0, Y + CARD_H / 2 - 4, "<", S, c.accent, c.bg);
        if (top + SHOWN < (int)open_.size()) label(W - 6, Y + CARD_H / 2 - 4, ">", S, c.accent, c.bg);
    };
    auto pick = [&]() { return open_.empty() ? std::string(DESKTOP) : front = current = open_[selected].id; };
    if (holding) { // give a quick Alt+Tab the chance to skip the drawing
        uint32_t until = millis() + 120;
        while (kbd::altDown() && (int32_t)(millis() - until) < 0) delay(5);
        if (!kbd::altDown() && other) return pick();
    }
    all();
    while (true) {
        kbd::Event ev;
        bool got = kbd::readRaw(ev, 30);
        if (holding && !kbd::altDown()) {
            holding = false;
            if (!got && other) return pick();
        }
        if (!got) continue;
        int n = (int)open_.size();
        switch (ev.nav()) {
            case kbd::Esc: return DESKTOP;
            case kbd::Enter: return pick();
            case kbd::Tab:
            case kbd::Right:
            case kbd::Down:
                if (n) selected = (selected + 1) % n;
                break;
            case kbd::Left:
            case kbd::Up:
                if (n) selected = (selected + n - 1) % n;
                break;
            case kbd::Backspace: {
                if (!n || ev.has(kbd::REPEAT)) continue;
                std::string id = open_[selected].id;
                if (const App *a = app(id))
                    if (a->close) a->close();
                closed(id.c_str());
                if (selected >= (int)open_.size()) selected = std::max(0, (int)open_.size() - 1);
                break;
            }
            case kbd::Char:
                if (globalKey(ev) && leaving()) return DESKTOP; // Alt + F and so on, the caller takes the target
                continue;
            default: continue;
        }
        all();
    }
}

} // namespace shell
