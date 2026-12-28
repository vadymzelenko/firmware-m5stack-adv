#include "host.h"
#include "modules/pocket/logic/js_lang.h"
#include "host_gfx.h"
#include "modules/pocket/shell.h"
#ifdef HAVE_JS
#include "modules/pocket/logic/js_parse.h"
extern "C" const JSSTDLibraryDef js_stdlib;
#endif
#include "modules/pocket/files.h"
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <vector>

std::string sdRoot;
bool screenOn = true, radiosFreed = false, altHeld = false;
std::string ranScript;
plat::ScriptError scriptResult;
static void (*service)() = nullptr;
std::map<std::string, std::string> nvs;
FakeAudio fake;
int failures = 0;
uint32_t heapFree = 150000;
bool wifiIsOn = false;

// ---------------------------------------------------------------- clock
static uint32_t now = 1000;
static void advance(uint32_t ms) {
    while (ms > 20) { // the background service runs all the time
        advance(20);
        ms -= 20;
    }
    now += ms;
    if (fake.status.state == audio::State::Playing) {
        fake.status.positionMs += ms;
        if (fake.status.positionMs >= fake.trackMs) fake.status.state = audio::State::Ended;
    }
    if (service) service();
}
uint32_t millis() { return now; }
void delay(uint32_t ms) { advance(ms); }

// ---------------------------------------------------------------- platform
namespace plat {
const char *SD_ROOT = "/tmp";
bool sdReady() { return true; }
void idle() {}
uint32_t freeHeap() { return heapFree; }
bool room(uint32_t bytes, uint32_t) { return heapFree >= bytes; }
bool roomForAudio() { return room(80000, 0); }
void dropIdleWifi() {}
static uint32_t rnd = 12345;
uint32_t random32() { return rnd = rnd * 1664525u + 1013904223u; }
int batteryPercent() { return 85; }
bool loadBlob(const char *k, void *d, size_t n) {
    if (!nvs.count(k) || nvs[k].size() != n) return false;
    memcpy(d, nvs[k].data(), n);
    return true;
}
void saveBlob(const char *k, const void *d, size_t n) { nvs[k] = std::string((const char *)d, n); }
std::string loadString(const char *k) { return nvs[k]; }
void saveString(const char *k, const std::string &v) { nvs[k] = v; }
void screen(bool on) { screenOn = on; }
void keepAwake() {}
void freeForAudio() { radiosFreed = true; }
bool charging() { return false; }
std::string clockText() { return "12:45"; }
bool sdPresent() { return true; }
bool wifiOn() { return wifiIsOn; }
void startService(void (*fn)()) { service = fn; }
void stopService() { service = nullptr; }
bool checkScript(const char *text, size_t size, ScriptError &e) {
#ifdef HAVE_JS
    static uint64_t memory[4096];
    js::ParseError p;
    std::string modern;
    if (js::translate(text, size, modern)) text = modern.c_str(), size = modern.size();
    if (!js::parse(js_stdlib, memory, sizeof(memory), text, size, p)) return false;
    e.line = p.line;
    e.column = p.column;
    e.text = p.text;
    return true;
#else
    (void)text, (void)size, (void)e;
    return false;
#endif
}
bool runScript(const std::string &path, ScriptError &e) {
    ranScript = path;
    e = scriptResult;
    scriptResult = ScriptError();
    return !e.text.empty();
}
} // namespace plat

void bruceFileActions(const std::string &path) { printf("bruce actions: %s\n", path.c_str()); }

// ---------------------------------------------------------------- audio
namespace audio {
bool begin() { return fake.open = true; }
void end() { fake.open = false; }
void play(const std::string &path, uint32_t from, bool paused) {
    fake.path = path;
    fake.plays++;
    fake.status = {paused ? State::Paused : State::Playing, from, fake.trackMs, 192};
    if (!fake.failOn.empty() && path.find(fake.failOn) != std::string::npos) fake.status.state = State::Failed;
}
void pause(bool p) {
    if (p && fake.status.state == State::Playing) fake.status.state = State::Paused;
    else if (!p && fake.status.state == State::Paused) fake.status.state = State::Playing;
}
void seek(uint32_t ms) { fake.status.positionMs = ms; }
void setVolume(int s) { fake.volume = s; }
Status status() { return fake.status; }
} // namespace audio

// ---------------------------------------------------------------- keyboard script
struct Step {
    enum { Key, Wait, Call, G0 } type;
    kbd::Event ev;
    uint32_t ms;
    std::function<void()> fn;
};
static std::deque<Step> script;
static bool g0State = false;
static const char *running = "";

void at(const std::function<void()> &fn) { script.push_back({Step::Call, {}, 0, fn}); }
void wait(uint32_t ms) { script.push_back({Step::Wait, {}, ms, nullptr}); }
void g0(uint32_t ms) {
    script.push_back({Step::G0, {}, 1, nullptr});
    wait(ms);
    script.push_back({Step::G0, {}, 0, nullptr});
    wait(60);
}
void key(kbd::Code c, uint8_t mods) {
    kbd::Event e;
    e.code = c;
    e.mods = mods;
    script.push_back({Step::Key, e, 0, nullptr});
}
void ch(char c, uint8_t mods) {
    kbd::Event e;
    e.code = kbd::Char;
    e.base = c;
    e.ch = (mods & kbd::SHIFT_KEY) && c >= 'a' && c <= 'z' ? c - 32 : c;
    if ((mods & kbd::SHIFT_KEY) && c == '/') e.ch = '?';
    if ((mods & kbd::SHIFT_KEY) && c == '1') e.ch = '!';
    if ((mods & kbd::SHIFT_KEY) && c == '0') e.ch = ')';
    e.mods = mods;
    if (mods & kbd::FN) {
        kbd::Code n = e.nav();
        if (n != kbd::Char) e.code = n;
    }
    script.push_back({Step::Key, e, 0, nullptr});
}
void typeText(const std::string &s) {
    for (char c : s) {
        if (c == '\n') key(kbd::Enter);
        else if (c >= 'A' && c <= 'Z') ch(c + 32, kbd::SHIFT_KEY);
        else ch(c);
    }
}

namespace kbd {
bool altDown() { return altHeld; }
void setAlt(bool down) { altHeld = down; }
Capture::Capture() {}
Capture::~Capture() {}
void flush() {}
bool g0Down() { return g0State; }
bool read(Event &ev, uint32_t waitMs) {
    while (true) {
        if (waitMs && shell::leaving()) {
            ev = Event();
            ev.code = Leave;
            return true;
        }
        if (!readRaw(ev, waitMs)) return false;
        if (!shell::globalKey(ev)) return true;
    }
}
bool readRaw(Event &ev, uint32_t waitMs) {
    advance(1);
    if (!waitMs) return false; // polling for "Esc = stop" must not eat scripted keys
    while (true) {
        if (script.empty()) {
            printf("FAIL %s: the script ended but the app is still waiting for keys\n", running);
            shot("dry.png");
            exit(1);
        }
        Step &s = script.front();
        if (s.type == Step::Call) {
            auto fn = s.fn;
            script.pop_front();
            fn();
        } else if (s.type == Step::G0) {
            g0State = s.ms;
            script.pop_front();
        } else if (s.type == Step::Wait) {
            uint32_t n = std::min(s.ms, waitMs);
            s.ms -= n;
            advance(n);
            if (!s.ms) script.pop_front();
            return false;
        } else {
            ev = s.ev;
            script.pop_front();
            return true;
        }
    }
}
} // namespace kbd

void run(const std::function<void()> &app, const char *name) {
    running = name;
    app();
    while (!script.empty() && script.front().type != Step::Key) {
        if (script.front().type == Step::Call) script.front().fn();
        script.pop_front();
    }
    if (!script.empty()) {
        printf("FAIL %s: the app has closed with %zu steps left\n", name, script.size());
        failures++;
        script.clear();
    }
    g0State = false;
}

// ---------------------------------------------------------------- screen
static uint16_t fb[gfx::W * gfx::H];
void hostPixel(int x, int y, uint16_t c) {
    if (x < 0 || y < 0 || x >= gfx::W || y >= gfx::H) {
        static bool told = false;
        if (!told) printf("note: drawing outside of the screen (%d, %d) in %s\n", x, y, running);
        if (!told) failures++;
        told = true;
        return;
    }
    fb[y * gfx::W + x] = c;
}
void shot(const std::string &file) {
    const char *dir = getenv("SHOTS");
    if (!dir) return;
    std::string p = std::string(dir) + "/" + file.substr(0, file.rfind('.')) + ".ppm";
    FILE *f = fopen(p.c_str(), "wb");
    if (!f) return;
    const int S = 3;
    fprintf(f, "P6 %d %d 255\n", gfx::W * S, gfx::H * S);
    for (int y = 0; y < gfx::H * S; y++)
        for (int x = 0; x < gfx::W * S; x++) {
            uint16_t c = fb[y / S * gfx::W + x / S];
            uint8_t rgb[3] = {(uint8_t)((c >> 11) * 255 / 31), (uint8_t)(((c >> 5) & 63) * 255 / 63), (uint8_t)((c & 31) * 255 / 31)};
            fwrite(rgb, 1, 3, f);
        }
    fclose(f);
}
void shotLater(const std::string &file) {
    at([file] { shot(file); });
}
