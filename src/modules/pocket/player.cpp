#include "player.h"
#include "audio_engine.h"
#include "fsops.h"
#include "logic/click_detector.h"
#include "logic/play_queue.h"
#include "logic/utf8.h"
#include "playlist.h"
#include "ui.h"
#include <algorithm>
#include <cstdio>
#include <memory>

using namespace gfx;

namespace {

constexpr uint32_t LOCK_AFTER_MS = 15000;
constexpr uint32_t SAVE_EVERY_MS = 30000;
constexpr uint32_t MAX_FAILURES = 10;

struct Saved {
    uint8_t version = 1;
    uint8_t volume = 10;
    uint32_t positionMs = 0;
    PlayQueue::State queue;
};

std::string clockText(uint32_t ms) {
    char b[16];
    uint32_t s = ms / 1000;
    if (s >= 3600) snprintf(b, sizeof(b), "%u:%02u:%02u", (unsigned)(s / 3600), (unsigned)(s / 60 % 60), (unsigned)(s % 60));
    else snprintf(b, sizeof(b), "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
    return b;
}

class Player {
public:
    void run(const std::string &startWith);

private:
    enum class Screen { Now, Library };

    // ---- playback
    bool openLibrary(bool force);
    void playCurrent(uint32_t fromMs, bool paused);
    void togglePause();
    void skip(bool forward);
    void seekBy(int32_t ms);
    void changeVolume(int by);
    void cycleMode();
    void service(); // everything that must go on whatever is on the screen
    void save(bool withTrack);

    // ---- lock
    void lock();
    void unlock();

    // ---- drawing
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
    void redraw() { _screen == Screen::Now ? drawNow() : drawLibrary(); }
    void onNowKey(const kbd::Event &ev);
    void onLibraryKey(const kbd::Event &ev);
    void find(bool again);
    void help();

    Playlist _list;
    PlayQueue _queue;
    std::string _path; // of the current track, relative
    std::unique_ptr<ui::List> _view;
    std::string _needle;
    ClickDetector _g0;
    Screen _screen = Screen::Now;
    bool _quit = false, _locked = false, _dirty = false;
    bool _covered = false; // a dialog is open, do not draw over it
    int _volume = 10;
    uint32_t _failures = 0, _lastKey = 0, _lastSave = 0, _shownSecond = 0;
    audio::State _shownState = audio::State::Idle;
};

// ---------------------------------------------------------------- playback

bool Player::openLibrary(bool force) {
    ui::progressReset();
    clear(colors().bg);
    ui::header("Music");
    auto progress = [](const char *stage, uint32_t n) { return ui::progress(stage, std::to_string(n) + " tracks", -1); };
    std::string root = std::string(plat::SD_ROOT) + "/music";
    Playlist::Status st = _list.open(root, force, progress);
    ui::progressReset();
    clear(colors().bg);
    switch (st) {
        case Playlist::Status::Ok: return true;
        case Playlist::Status::Empty: ui::message("No MP3 files yet. Copy music to the /music folder"); break;
        case Playlist::Status::Error: ui::message("Cannot read the music folder. Check the SD card"); break;
        case Playlist::Status::Cancelled: break;
    }
    return false;
}

void Player::playCurrent(uint32_t fromMs, bool paused) {
    _path = _list.path(_queue.track());
    audio::play(fsops::join(std::string(plat::SD_ROOT) + "/music", _path), fromMs, paused);
    _dirty = true;
    if (_locked || _covered) return;
    if (_screen == Screen::Now) drawNow();
    else if (_view) _view->draw();
}

void Player::togglePause() {
    audio::State s = audio::status().state;
    if (s == audio::State::Playing) {
        audio::pause(true);
        save(false);
    } else if (s == audio::State::Paused) audio::pause(false);
    else {
        _failures = 0;
        playCurrent(0, false);
    }
}

void Player::skip(bool forward) {
    _failures = 0;
    if (forward) _queue.next(plat::random32());
    else _queue.previous();
    playCurrent(0, false);
}

void Player::seekBy(int32_t ms) {
    audio::Status s = audio::status();
    if (!s.durationMs) return;
    int64_t to = (int64_t)s.positionMs + ms;
    if (to >= s.durationMs) return skip(true);
    audio::seek(to < 0 ? 0 : (uint32_t)to);
}

void Player::changeVolume(int by) {
    int v = std::max(0, std::min(audio::VOLUME_STEPS, _volume + by));
    if (v == _volume) return;
    _volume = v;
    audio::setVolume(v);
    _dirty = true;
    if (_screen == Screen::Now) drawVolume();
}

void Player::cycleMode() {
    PlayMode m = _queue.mode() == PlayMode::Order     ? PlayMode::Shuffle
                 : _queue.mode() == PlayMode::Shuffle ? PlayMode::RepeatOne
                                                      : PlayMode::Order;
    _queue.setMode(m, plat::random32());
    _dirty = true;
    if (_screen == Screen::Now) drawControls();
}

void Player::save(bool withTrack) {
    Saved s;
    s.volume = _volume;
    s.queue = _queue.state();
    s.positionMs = audio::status().positionMs;
    plat::saveBlob("player", &s, sizeof(s));
    if (withTrack) plat::saveString("track", _path);
    _dirty = false;
    _lastSave = millis();
}

void Player::service() {
    plat::keepAwake(); // the player has its own idea of when the screen goes dark

    audio::Status s = audio::status();
    if (s.state == audio::State::Ended) {
        _failures = 0;
        _queue.advance(plat::random32());
        playCurrent(0, false);
    } else if (s.state == audio::State::Failed && _failures < std::min(MAX_FAILURES, _list.count())) {
        _failures++; // damaged file: try the next one, but do not run through a whole broken card
        _queue.next(plat::random32());
        playCurrent(0, false);
    } else if (s.state == audio::State::Failed) {
        if (!_locked && !_covered) ui::footer("Cannot play these files. Check the card");
    } else if (s.state == audio::State::Playing && s.positionMs > 3000) _failures = 0;

    switch (_g0.update(kbd::g0Down(), millis())) {
        case Click::Single: togglePause(); break;
        case Click::Double: skip(true); break;
        case Click::Hold: skip(false); break;
        default: break;
    }

    uint32_t now = millis();
    static std::string savedPath;
    if (_dirty && now - _lastSave > 2000) {
        save(_path != savedPath);
        savedPath = _path;
    } else if (s.state == audio::State::Playing && now - _lastSave > SAVE_EVERY_MS) save(false);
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
    uint32_t until = millis() + 1200;
    while ((int32_t)(millis() - until) < 0) {
        service();
        delay(20);
    }
    plat::screen(false);
    save(true);
    kbd::flush();
}

void Player::unlock() {
    _locked = false;
    _lastKey = millis();
    clear(colors().bg);
    redraw();
    plat::screen(true);
}

// ---------------------------------------------------------------- drawing

void Player::drawNow() {
    Colors c = colors();
    char right[32];
    int bat = plat::batteryPercent();
    if (bat >= 0) snprintf(right, sizeof(right), "%u/%u  %d%%", (unsigned)_queue.track() + 1, (unsigned)_list.count(), bat);
    else snprintf(right, sizeof(right), "%u/%u", (unsigned)_queue.track() + 1, (unsigned)_list.count());
    ui::header("Music", right);

    std::string title = Playlist::title(_path);
    auto lines = ui::wrap(title, 25, 1);
    lines.resize(1);
    size_t rest = title.find_first_not_of(' ', lines[0].size());
    lines.push_back(rest == std::string::npos ? "" : ui::ellipsis(title.substr(rest), 25));
    fill(0, 17, W, 5, c.bg);
    for (int i = 0; i < 2; i++) {
        fill(0, 22 + i * 14, 6, 14, c.bg);
        text(6, 22 + i * 14, lines[i].c_str(), 25, M, c.text, c.bg);
    }
    text(6, 52, ui::ellipsis(Playlist::folder(_path), 38).c_str(), 38, S, c.dim, c.bg);
    drawProgress(true);
    drawControls();
    ui::footer("; . volume  , / track  L list  H help");
}

void Player::drawProgress(bool force) {
    audio::Status s = audio::status();
    uint32_t second = s.positionMs / 1000;
    if (s.state != _shownState) {
        _shownState = s.state;
        if (!force) drawControls();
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
    audio::State s = audio::status().state;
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
    bool special = _queue.mode() != PlayMode::Order;
    label(6, cy - 10, "M mode", S, c.dim, c.bg);
    text(6, cy, names[(int)_queue.mode()], 9, M, special ? c.accent : c.text, c.bg);
    drawVolume();
}

void Player::drawVolume() {
    Colors c = colors();
    char b[24];
    snprintf(b, sizeof(b), "Volume %3d%%", _volume * 100 / audio::VOLUME_STEPS);
    label(W - 6 - 11 * 6, 95, b, S, c.dim, c.bg);
    for (int i = 0; i < 10; i++) {
        int h = 3 + i, on = _volume >= (i + 1) * 2 ? 2 : _volume * 1 >= i * 2 + 1 ? 1 : 0;
        uint16_t col = on == 2 ? c.accent : on == 1 ? blend(c.panel, c.accent, 128) : c.panel;
        fill(W - 6 - 60 + i * 6, 118 - h, 4, h, col);
    }
}

void Player::drawLibrary() {
    ui::header("Library", std::to_string(_list.count()) + " tracks");
    _view->draw();
    ui::footer("Enter=play  F=find  R=rescan  Esc=back");
}

void Player::help() {
    static const char *lines[] = {
        "Space, Enter  play / pause",
        ",  /          previous / next track",
        ";  .          volume",
        "[  ]          back / forward 10 s",
        "M             order, shuffle, repeat",
        "L             library",
        "Fn + Space    lock and unlock",
        "Side button   1 click play / pause",
        "              2 clicks next, hold prev",
        "Esc           stop and exit",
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
        case kbd::Up: changeVolume(+1); break;
        case kbd::Down: changeVolume(-1); break;
        case kbd::Left:
            if (!repeat) skip(false);
            break;
        case kbd::Right:
            if (!repeat) skip(true);
            break;
        case kbd::Enter: togglePause(); break;
        case kbd::Esc: _quit = true; break;
        case kbd::Tab:
            _screen = Screen::Library;
            _view->selected = _queue.track();
            drawLibrary();
            break;
        case kbd::Char:
            switch (ev.base) {
                case ' ':
                    if (!repeat) togglePause();
                    break;
                case '[': seekBy(-10000); break;
                case ']': seekBy(10000); break;
                case 'm':
                    if (!repeat) cycleMode();
                    break;
                case 'l':
                    _screen = Screen::Library;
                    _view->selected = _queue.track();
                    drawLibrary();
                    break;
                case 'h':
                    help();
                    redraw();
                    break;
                default: break;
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
    int32_t i = _list.search(_needle, _view->selected + (again ? 1 : 0));
    if (i >= 0) _view->selected = i;
    drawLibrary();
    if (i < 0) ui::footer("Nothing found");
    else ui::footer("N=next match  Enter=play  Esc=back");
}

void Player::onLibraryKey(const kbd::Event &ev) {
    if (_view->handle(ev)) return;
    switch (ev.code) {
        case kbd::Enter:
            _failures = 0;
            _queue.select(_view->selected, plat::random32());
            _screen = Screen::Now;
            ui::clearBody();
            playCurrent(0, false);
            break;
        case kbd::Esc:
        case kbd::Tab:
        case kbd::Backspace:
            showNow();
            break;
        case kbd::Char:
            if (ev.base == 'f') find(false);
            else if (ev.base == 'n') find(true);
            else if (ev.base == ' ') togglePause();
            else if (ev.base == 'l') showNow();
            else if (ev.base == 'r') {
                audio::pause(true);
                uint32_t at = audio::status().positionMs;
                std::string path = _path;
                if (!openLibrary(true)) {
                    _quit = true;
                    break;
                }
                int32_t i = _list.indexOf(path);
                PlayMode mode = _queue.mode();
                _queue.begin(_list.count(), plat::random32());
                _queue.select(i < 0 ? 0 : i, 0);
                _queue.setMode(mode, plat::random32());
                _view->setCount(_list.count());
                _view->selected = _queue.track();
                playCurrent(i < 0 ? 0 : at, true);
                drawLibrary();
            }
            break;
        default: break;
    }
}

void Player::run(const std::string &startWith) {
    kbd::Capture capture;
    clear(colors().bg);
    ui::header("Music");
    centered(60, "Loading...", M, colors().text, colors().bg);
    plat::freeForAudio();
    if (!plat::sdReady()) {
        ui::message("Insert an SD card");
        return;
    }
    if (!openLibrary(false)) return;
    if (!audio::begin()) {
        ui::message("Not enough memory for the player. Restart the device");
        return;
    }

    Saved saved;
    if (!plat::loadBlob("player", &saved, sizeof(saved)) || saved.version != 1) saved = Saved();
    _volume = std::min<int>(saved.volume, audio::VOLUME_STEPS);
    audio::setVolume(_volume);

    std::string wanted = startWith.empty() ? plat::loadString("track") : startWith;
    bool resumed = _queue.restore(saved.queue, _list.count()) && _list.path(_queue.track()) == wanted;
    if (!resumed) { // the library has changed or another track was chosen
        _queue.begin(_list.count(), plat::random32());
        int32_t i = wanted.empty() ? -1 : _list.indexOf(wanted);
        _queue.select(i < 0 ? 0 : i, 0);
        if (saved.queue.mode <= PlayMode::RepeatOne) _queue.setMode(saved.queue.mode, plat::random32());
        resumed = i >= 0;
    }
    _view.reset(new ui::List(_list.count(), [this](size_t i, ui::Row &row) {
        row.text = Playlist::title(_list.path(i));
        row.marked = i == _queue.track();
        row.icon = row.marked ? '>' : 'm';
    }));
    _lastKey = _lastSave = millis();
    ui::onWait = [this]() {
        _covered = true;
        service();
        _covered = false;
        return millis() - _lastKey > LOCK_AFTER_MS;
    };
    if (kbd::g0Down()) _g0.ignoreCurrentPress();

    if (startWith.empty()) playCurrent(resumed ? saved.positionMs : 0, true); // continue, but never blare out unasked
    else playCurrent(0, false);

    while (!_quit) {
        kbd::Event ev;
        bool got = kbd::read(ev, 20);
        service();
        if (_locked) {
            if (got && ev.base == ' ' && ev.has(kbd::FN)) unlock();
            continue;
        }
        if (got) {
            _lastKey = millis();
            if (ev.base == ' ' && ev.has(kbd::FN)) {
                if (!ev.has(kbd::REPEAT)) lock();
                continue;
            }
            if (_screen == Screen::Now) onNowKey(ev);
            else onLibraryKey(ev);
            _lastKey = millis();
        }
        if (_screen == Screen::Now) drawProgress(false);
        else _view->animate();
        if (millis() - _lastKey > LOCK_AFTER_MS) lock();
    }
    ui::onWait = nullptr;
    save(true);
    audio::end();
}

} // namespace

void musicPlayer(const std::string &startWith) {
    std::unique_ptr<Player> p(new Player());
    p->run(startWith);
}
