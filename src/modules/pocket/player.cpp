#include "player.h"
#include "fsops.h"
#include "logic/utf8.h"
#include "music.h"
#include "shell.h"
#include "ui.h"
#include <algorithm>
#include <cstdio>
#include <memory>

using namespace gfx;

int playerLockSeconds() {
    std::string s = plat::loadString("lockAfter");
    return s.empty() ? 15 : atoi(s.c_str());
}
void setPlayerLockSeconds(int seconds) { plat::saveString("lockAfter", std::to_string(seconds)); }

namespace {


std::string clockText(uint32_t ms) {
    char b[16];
    uint32_t s = ms / 1000;
    if (s >= 3600) snprintf(b, sizeof(b), "%u:%02u:%02u", (unsigned)(s / 3600), (unsigned)(s / 60 % 60), (unsigned)(s % 60));
    else snprintf(b, sizeof(b), "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
    return b;
}

// The screen of the player. The music itself lives in music.cpp and goes on without it.
class Player {
public:
    void run(const std::string &startWith);

private:
    enum class Screen { Now, Library };

    bool lockDue() const { return _lockAfterMs && millis() - _lastKey > _lockAfterMs; }
    void lock();
    void unlock();

    void refresh(); // whatever has changed since the last call
    void drawNow();
    void drawProgress(bool force);
    void drawControls();
    void drawVolume();
    void drawLibrary();
    void showNow() {
        _screen = Screen::Now;
        ui::clearBody();
        drawNow();
    }
    void showLibrary() {
        _screen = Screen::Library;
        _view->selected = music::now().index;
        drawLibrary();
    }
    void redraw() { _screen == Screen::Now ? drawNow() : drawLibrary(); }
    void onNowKey(const kbd::Event &ev);
    void onLibraryKey(const kbd::Event &ev);
    void find(bool again);
    void rescan();
    void help();
    void idle() {
        plat::keepAwake(); // the player has its own idea of when the screen goes dark
        _lastKey = millis();
    }

    std::unique_ptr<ui::List> _view;
    std::string _needle;
    Screen _screen = Screen::Now;
    bool _quit = false, _locked = false;
    const uint32_t _lockAfterMs = playerLockSeconds() * 1000;
    uint32_t _lastKey = 0, _shownSecond = 0, _shownChanges = 0;
    audio::State _shownState = audio::State::Idle;
};

const char *problem(music::Start s) {
    switch (s) {
        case music::Start::NoTracks: return "No MP3 files yet. Copy music to the /music folder";
        case music::Start::CannotRead: return "Cannot read the music folder. Check the SD card";
        case music::Start::NoMemory: return "Not enough memory for the player. Restart the device";
        default: return nullptr;
    }
}

music::Start withProgress(const std::function<music::Start(const Playlist::Progress &)> &job) {
    ui::progressReset();
    clear(colors().bg);
    ui::header("Music");
    music::Start r = job([](const char *stage, uint32_t n) { return ui::progress(stage, std::to_string(n) + " tracks", -1); });
    ui::progressReset();
    clear(colors().bg);
    if (const char *p = problem(r)) ui::message(p);
    return r;
}

// ---------------------------------------------------------------- pocket mode

void Player::lock() {
    Colors c = colors();
    clear(c.bg);
    centered(34, "Locked", L, c.accent, c.bg);
    centered(60, "Fn + Space = unlock", M, c.text, c.bg);
    centered(84, "Side button: 1 click play / pause", S, c.dim, c.bg);
    centered(96, "2 clicks next, hold previous", S, c.dim, c.bg);
    _locked = true;
    shell::lockKeys(true);
    delay(1200);
    plat::screen(false);
    music::save();
    kbd::flush();
}

void Player::unlock() {
    _locked = false;
    shell::lockKeys(false);
    idle();
    clear(colors().bg);
    redraw();
    plat::screen(true);
}

// ---------------------------------------------------------------- drawing

void Player::refresh() {
    music::Now n = music::now();
    if (n.changes != _shownChanges) redraw();
    else if (_screen == Screen::Now) drawProgress(false);
    else _view->animate();
}

void Player::drawNow() {
    Colors c = colors();
    music::Now n = music::now();
    _shownChanges = n.changes;
    char right[32];
    int bat = plat::batteryPercent();
    if (bat >= 0) snprintf(right, sizeof(right), "%u/%u  %d%%", (unsigned)n.index + 1, (unsigned)n.count, bat);
    else snprintf(right, sizeof(right), "%u/%u", (unsigned)n.index + 1, (unsigned)n.count);
    ui::header("Music", right);

    const std::string path = music::path();
    std::string title = Playlist::title(path);
    shell::opened("music", title);
    auto lines = ui::wrap(title, 25, 1);
    lines.resize(1);
    size_t rest = title.find_first_not_of(' ', lines[0].size());
    lines.push_back(rest == std::string::npos ? "" : ui::ellipsis(title.substr(rest), 25));
    fill(0, 17, W, 5, c.bg);
    for (int i = 0; i < 2; i++) {
        fill(0, 22 + i * 14, 6, 14, c.bg);
        text(6, 22 + i * 14, lines[i].c_str(), 25, M, c.text, c.bg);
    }
    text(6, 52, ui::ellipsis(Playlist::folder(path), 38).c_str(), 38, S, c.dim, c.bg);
    drawProgress(true);
    drawControls();
    if (n.broken) ui::footer("Cannot play these files. Check the card");
    else ui::footer("; . volume  , / track  L list  H help");
}

void Player::drawProgress(bool force) {
    audio::Status s = audio::status();
    uint32_t second = s.positionMs / 1000;
    bool broken = s.state == audio::State::Failed && _shownState != s.state && music::now().broken;
    if (s.state != _shownState) {
        _shownState = s.state;
        if (!force) drawControls();
        if (broken) ui::footer("Cannot play these files. Check the card");
    } else if (!force && second == _shownSecond) return;
    _shownSecond = second;
    Colors c = colors();
    const int x = 6, w = W - 12, y = 66;
    int on = s.durationMs ? (int)((uint64_t)w * std::min(s.positionMs, s.durationMs) / s.durationMs) : 0;
    fill(x, y, on, 5, c.accent);
    fill(x + on, y, w - on, 5, c.panel);
    text(6, y + 9, clockText(s.positionMs).c_str(), 8, S, c.text, c.bg);
    std::string total = s.durationMs ? clockText(s.durationMs) : "-:--";
    std::string info = s.bitrateKbps ? std::to_string(s.bitrateKbps) + " kbps  " : "";
    std::string r = info + total;
    r.insert(0, r.size() < 20 ? 20 - r.size() : 0, ' ');
    text(W - 6 - 20 * 6, y + 9, r.c_str(), 20, S, c.dim, c.bg);
}

void Player::drawControls() {
    Colors c = colors();
    music::Now n = music::now();
    audio::State s = n.audio.state;
    const int cx = W / 2, cy = 105;
    // previous / play / next
    circleFill(cx, cy, 14, c.accent);
    if (s == audio::State::Playing) {
        fill(cx - 5, cy - 6, 4, 13, c.onAccent);
        fill(cx + 2, cy - 6, 4, 13, c.onAccent);
    } else triangle(cx - 4, cy - 7, cx - 4, cy + 7, cx + 8, cy, c.onAccent);
    triangle(cx - 25, cy, cx - 34 + 18, cy - 6, cx - 34 + 18, cy + 6, c.text);
    fill(cx - 27, cy - 6, 2, 13, c.text);
    triangle(cx + 25, cy, cx + 34 - 18, cy - 6, cx + 34 - 18, cy + 6, c.text);
    fill(cx + 26, cy - 6, 2, 13, c.text);
    // mode
    static const char *names[] = {"In order", "Shuffle", "Repeat 1"};
    bool special = n.mode != PlayMode::Order;
    label(6, cy - 10, "M mode", S, c.dim, c.bg);
    text(6, cy, names[(int)n.mode], 9, M, special ? c.accent : c.text, c.bg);
    drawVolume();
}

void Player::drawVolume() {
    Colors c = colors();
    char b[24];
    int volume = music::now().volume;
    snprintf(b, sizeof(b), "Volume %3d%%", volume * 100 / audio::VOLUME_STEPS);
    label(W - 6 - 11 * 6, 95, b, S, c.dim, c.bg);
    for (int i = 0; i < 10; i++) {
        int h = 3 + i, on = volume >= (i + 1) * 2 ? 2 : volume >= i * 2 + 1 ? 1 : 0;
        uint16_t col = on == 2 ? c.accent : on == 1 ? blend(c.panel, c.accent, 128) : c.panel;
        fill(W - 6 - 60 + i * 6, 118 - h, 4, h, col);
    }
}

void Player::drawLibrary() {
    music::Now n = music::now();
    _shownChanges = n.changes;
    ui::header("Library", std::to_string(n.count) + " tracks");
    _view->draw();
    ui::footer("Enter=play  F=find  R=rescan  Esc=back");
}

void Player::help() {
    static const char *lines[] = {
        "Space, Enter  play / pause",
        ",  /          previous / next track",
        ";  .          volume",
        "[ ]           back / forward 10 s",
        "M             order, shuffle, repeat",
        "L             library",
        "Fn + Space    lock and unlock",
        "Side button   1 click play / pause",
        "              2 clicks next, hold prev",
        "Esc           desktop, music goes on",
        "X             stop and close",
    };
    Colors c = colors();
    ui::header("Player keys");
    ui::clearBody();
    for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); i++)
        label(4, ui::BODY_Y + 3 + i * 10, lines[i], S, c.text, c.bg);
    ui::footer("any key = back");
    ui::waitKey();
    clear(colors().bg);
}

// ---------------------------------------------------------------- keys

void Player::onNowKey(const kbd::Event &ev) {
    bool repeat = ev.has(kbd::REPEAT);
    switch (ev.nav()) {
        case kbd::Up: music::changeVolume(+1); break;
        case kbd::Down: music::changeVolume(-1); break;
        case kbd::Left:
            if (!repeat) music::skip(false);
            break;
        case kbd::Right:
            if (!repeat) music::skip(true);
            break;
        case kbd::Enter: music::toggle(); break;
        case kbd::Esc: _quit = true; break;
        case kbd::Tab: showLibrary(); break;
        case kbd::Char:
            if (ev.base == '[') music::seekBy(-10000);
            else if (ev.base == ']') music::seekBy(10000);
            else if (repeat) break;
            else if (ev.base == ' ') music::toggle();
            else if (ev.base == 'm') music::cycleMode();
            else if (ev.base == 'l') showLibrary();
            else if (ev.base == 'x') {
                music::stop();
                _quit = true;
            } else if (ev.base == 'h') {
                help();
                redraw();
            }
            break;
        default: break;
    }
}

void Player::find(bool again) {
    if (!again || _needle.empty()) {
        bool ok = ui::prompt("Find a track", _needle, 60);
        if (!ok || _needle.empty()) return drawLibrary();
    }
    int32_t i = music::find(_needle, _view->selected + (again ? 1 : 0));
    if (i >= 0) _view->selected = i;
    drawLibrary();
    if (i < 0) ui::footer("Nothing found");
    else ui::footer("N=next match  Enter=play  Esc=back");
}

void Player::rescan() {
    if (withProgress([](const Playlist::Progress &p) { return music::rescan(p); }) != music::Start::Ok) {
        music::stop();
        _quit = true;
        return;
    }
    _view->setCount(music::now().count);
    showLibrary();
}

void Player::onLibraryKey(const kbd::Event &ev) {
    if (_view->handle(ev)) return;
    switch (ev.code) {
        case kbd::Enter:
            music::select(_view->selected);
            showNow();
            break;
        case kbd::Esc:
        case kbd::Tab:
        case kbd::Backspace: showNow(); break;
        case kbd::Char:
            if (ev.has(kbd::REPEAT)) break;
            if (ev.base == 'f') find(false);
            else if (ev.base == 'n') find(true);
            else if (ev.base == ' ') music::toggle();
            else if (ev.base == 'l') showNow();
            else if (ev.base == 'r') rescan();
            break;
        default: break;
    }
}

void Player::run(const std::string &startWith) {
    kbd::Capture capture;
    clear(colors().bg);
    ui::header("Music");
    if (!music::active()) centered(60, "Loading...", M, colors().text, colors().bg);
    if (!plat::sdReady()) {
        ui::message("Insert an SD card");
        return;
    }
    if (music::active()) music::start(startWith, nullptr);
    else if (withProgress([&](const Playlist::Progress &p) { return music::start(startWith, p); }) != music::Start::Ok) return;

    _view.reset(new ui::List(music::now().count, [](size_t i, ui::Row &row) {
        row.text = Playlist::title(music::pathOf(i));
        row.marked = i == music::now().index;
        row.icon = row.marked ? '>' : 'm';
    }));
    ui::onWait = [this]() {
        plat::keepAwake();
        return lockDue();
    };
    if (kbd::g0Down()) music::ignoreButton();
    idle();
    drawNow();

    while (!_quit) {
        kbd::Event ev;
        bool got = kbd::read(ev, 20);
        plat::keepAwake();
        if (_locked) {
            if (got && ev.base == ' ' && ev.has(kbd::FN)) unlock();
            continue;
        }
        if (got && ev.code == kbd::Leave) break;
        if (got) {
            idle();
            if (ev.base == ' ' && ev.has(kbd::FN)) {
                if (!ev.has(kbd::REPEAT)) lock();
                continue;
            }
            if (_screen == Screen::Now) onNowKey(ev);
            else onLibraryKey(ev);
            idle();
        }
        if (_quit) break;
        refresh();
        if (lockDue()) lock();
    }
    ui::onWait = nullptr;
    // Leaving the screen keeps the music. Paused and closed with Esc: give the memory back.
    if (_quit && music::active() && music::now().audio.state != audio::State::Playing) music::stop();
    if (!music::active()) shell::closed("music");
}

} // namespace

void musicPlayer(const std::string &startWith) {
    std::unique_ptr<Player> p(new Player());
    p->run(startWith);
}
