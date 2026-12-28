#include "music.h"
#include "fsops.h"
#include "logic/click_detector.h"
#include "plat.h"
#include <algorithm>
#include <memory>
#include <atomic>
#include <mutex>

namespace music {

namespace {

constexpr uint32_t SAVE_EVERY_MS = 30000;
constexpr uint32_t MAX_FAILURES = 10;

struct Saved {
    uint8_t version = 1;
    uint8_t volume = 10;
    uint32_t positionMs = 0;
    PlayQueue::State queue;
};

struct Core {
    Playlist list;
    PlayQueue queue;
    std::string path, savedPath;
    ClickDetector g0;
    int volume = 10;
    bool dirty = false;
    uint32_t failures = 0, lastSave = 0, changes = 0;
};

std::recursive_mutex lock;
std::unique_ptr<Core> core;
using Guard = std::lock_guard<std::recursive_mutex>;

struct {
    bool waiting = false, playing = false;
    std::string path;
} interrupted;
bool serviceRuns = false;

constexpr uint32_t STARVING = 7000; // with WiFi on, new packets need some memory at any time

std::string root() { return std::string(plat::SD_ROOT) + "/music"; }

void play(uint32_t fromMs, bool paused) {
    core->path = core->list.path(core->queue.track());
    audio::play(fsops::join(root(), core->path), fromMs, paused);
    core->dirty = true;
    core->changes++;
}

void saveNow() {
    Saved s;
    s.volume = core->volume;
    s.queue = core->queue.state();
    s.positionMs = audio::status().positionMs;
    plat::saveBlob("player", &s, sizeof(s));
    if (core->path != core->savedPath) plat::saveString("track", core->path);
    core->savedPath = core->path;
    core->dirty = false;
    core->lastSave = millis();
}

Start result(Playlist::Status s) {
    switch (s) {
        case Playlist::Status::Ok: return Start::Ok;
        case Playlist::Status::Empty: return Start::NoTracks;
        case Playlist::Status::Cancelled: return Start::Cancelled;
        default: return Start::CannotRead;
    }
}

// The lock is held
void unload(bool comesBack) {
    interrupted.waiting = comesBack;
    if (comesBack) {
        audio::State s = audio::status().state;
        interrupted.playing = s == audio::State::Playing || s == audio::State::Ended;
        interrupted.path = core->path;
    }
    saveNow();
    core.reset();
    audio::end();
}
void endService() {
    if (serviceRuns) plat::stopService();
    serviceRuns = false;
}

// Decoder, volume, mode and place in the list
Start begin(std::unique_ptr<Core> c, const std::string &wantedPath, bool playAtOnce) {
    if (!audio::begin()) return Start::NoMemory;

    Saved saved;
    if (!plat::loadBlob("player", &saved, sizeof(saved)) || saved.version != 1) saved = Saved();
    c->volume = std::min<int>(saved.volume, audio::VOLUME_STEPS);
    audio::setVolume(c->volume);

    std::string wanted = wantedPath.empty() ? plat::loadString("track") : wantedPath;
    uint32_t count = c->list.count();
    bool resumed = c->queue.restore(saved.queue, count) && c->list.path(c->queue.track()) == wanted;
    if (!resumed) { // the library has changed or another track was chosen
        c->queue.begin(count, plat::random32());
        int32_t i = wanted.empty() ? -1 : c->list.indexOf(wanted);
        c->queue.select(i < 0 ? 0 : i, 0);
        if (saved.queue.mode <= PlayMode::RepeatOne) c->queue.setMode(saved.queue.mode, plat::random32());
        resumed = i >= 0;
    }
    c->lastSave = millis();
    Guard g(lock);
    core = std::move(c);
    if (wantedPath.empty()) play(resumed ? saved.positionMs : 0, !playAtOnce);
    else play(0, false);
    interrupted.waiting = false;
    serviceRuns = true;
    plat::startService(service);
    return Start::Ok;
}

} // namespace

bool active() { return (bool)core; }

Start start(const std::string &wantedPath, const Playlist::Progress &progress) {
    {
        Guard g(lock);
        if (core) {
            int32_t i = wantedPath.empty() ? -1 : core->list.indexOf(wantedPath);
            if (i >= 0) select(i);
            return Start::Ok;
        }
    }
    endService();
    plat::freeForAudio();
    std::unique_ptr<Core> c(new Core());
    Start r = result(c->list.open(root(), false, progress));
    if (r != Start::Ok) return r;
    // Continues, but never blares out unasked: only when it was playing until something needed the memory
    return begin(std::move(c), wantedPath, interrupted.waiting && interrupted.playing);
}

void stop() {
    {
        Guard g(lock);
        if (core) unload(false);
        interrupted.waiting = false;
    }
    endService();
}

void suspend() {
    {
        Guard g(lock);
        if (!core) return;
        unload(true);
    }
    endService();
}

void yieldFor(uint32_t bytes, uint32_t block) {
    if (active() && !plat::room(bytes, block)) suspend();
}

bool suspended() { return interrupted.waiting; }

bool resume() {
    if (active()) return true;
    if (!interrupted.waiting) return false;
    if (!interrupted.playing) return false; // paused before: the player continues there when it is opened
    if (!plat::roomForAudio()) return false;
    if (!plat::sdReady()) { // the card is gone. (Some tools unmount it, then this brings it back)
        interrupted.waiting = false;
        return false;
    }
    endService(); // still there when the service has unloaded the player itself
    std::unique_ptr<Core> c(new Core());
    if (!c->list.reopen(root())) {
        interrupted.waiting = false;
        return false;
    }
    return begin(std::move(c), "", true) == Start::Ok;
}

Start rescan(const Playlist::Progress &progress) {
    Guard g(lock);
    if (!core) return Start::CannotRead;
    audio::pause(true);
    uint32_t at = audio::status().positionMs;
    std::string path = core->path;
    Start r = result(core->list.open(root(), true, progress));
    if (r != Start::Ok) return r;
    int32_t i = core->list.indexOf(path);
    PlayMode mode = core->queue.mode();
    core->queue.begin(core->list.count(), plat::random32());
    core->queue.select(i < 0 ? 0 : i, 0);
    core->queue.setMode(mode, plat::random32());
    play(i < 0 ? 0 : at, true);
    return Start::Ok;
}

Now now() {
    Now n;
    Guard g(lock);
    if (!core) return n;
    n.audio = audio::status();
    n.mode = core->queue.mode();
    n.index = core->queue.track();
    n.count = core->list.count();
    n.volume = core->volume;
    n.changes = core->changes;
    n.broken = n.audio.state == audio::State::Failed && core->failures >= std::min(MAX_FAILURES, n.count);
    return n;
}

std::string path() {
    Guard g(lock);
    return core ? core->path : interrupted.waiting ? interrupted.path : "";
}
std::string pathOf(uint32_t index) {
    Guard g(lock);
    return core ? core->list.path(index) : "";
}
int32_t find(const std::string &text, uint32_t from) {
    Guard g(lock);
    return core ? core->list.search(text, from) : -1;
}

static std::atomic<Request> requested{Request::None};
void request(Request r) { requested = r; }

void toggle() {
    Guard g(lock);
    if (!core) return;
    audio::State s = audio::status().state;
    if (s == audio::State::Playing) {
        audio::pause(true);
        saveNow();
    } else if (s == audio::State::Paused) audio::pause(false);
    else {
        core->failures = 0;
        play(0, false);
    }
}

void skip(bool forward) {
    Guard g(lock);
    if (!core) return;
    core->failures = 0;
    if (forward) core->queue.next(plat::random32());
    else core->queue.previous();
    play(0, false);
}

void seekBy(int32_t ms) {
    Guard g(lock);
    if (!core) return;
    audio::Status s = audio::status();
    if (!s.durationMs) return;
    int64_t to = (int64_t)s.positionMs + ms;
    if (to >= s.durationMs) return skip(true);
    audio::seek(to < 0 ? 0 : (uint32_t)to);
}

int storedVolume() {
    Guard g(lock);
    if (core) return core->volume;
    Saved s;
    plat::loadBlob("player", &s, sizeof(s));
    return s.volume;
}
void storeVolume(int volume) {
    Guard g(lock);
    if (core) return changeVolume(volume - core->volume);
    Saved s;
    plat::loadBlob("player", &s, sizeof(s));
    s.volume = (uint8_t)std::max(0, std::min(audio::VOLUME_STEPS, volume));
    plat::saveBlob("player", &s, sizeof(s));
}

void changeVolume(int by) {
    Guard g(lock);
    if (!core) return;
    int v = std::max(0, std::min(audio::VOLUME_STEPS, core->volume + by));
    if (v == core->volume) return;
    core->volume = v;
    audio::setVolume(v);
    core->dirty = true;
    core->changes++;
}

void cycleMode() {
    Guard g(lock);
    if (!core) return;
    PlayMode m = core->queue.mode();
    m = m == PlayMode::Order ? PlayMode::Shuffle : m == PlayMode::Shuffle ? PlayMode::RepeatOne : PlayMode::Order;
    core->queue.setMode(m, plat::random32());
    core->dirty = true;
    core->changes++;
}

void select(uint32_t index) {
    Guard g(lock);
    if (!core) return;
    core->failures = 0;
    core->queue.select(index, plat::random32());
    play(0, false);
}

void save() {
    Guard g(lock);
    if (core) saveNow();
}

void ignoreButton() {
    Guard g(lock);
    if (core) core->g0.ignoreCurrentPress();
}

void service() {
    // Never wait here: while the library is scanned there is nothing to do anyway.
    std::unique_lock<std::recursive_mutex> l(lock, std::try_to_lock);
    if (!l.owns_lock() || !core) return;
    if (plat::wifiOn() && plat::freeHeap() < STARVING) { // better a pause than a crash
        unload(true);
        return;
    }

    switch (requested.exchange(Request::None)) {
        case Request::Toggle: toggle(); break;
        case Request::Next: skip(true); break;
        case Request::Previous: skip(false); break;
        case Request::Louder: changeVolume(+1); break;
        case Request::Quieter: changeVolume(-1); break;
        case Request::None: break;
    }
    audio::Status s = audio::status();
    if (s.state == audio::State::Ended) {
        core->failures = 0;
        core->queue.advance(plat::random32());
        play(0, false);
    } else if (s.state == audio::State::Failed && core->failures < std::min(MAX_FAILURES, core->list.count())) {
        core->failures++; // damaged file: try the next one, but do not run through a whole broken card
        core->queue.next(plat::random32());
        play(0, false);
    } else if (s.state == audio::State::Playing && s.positionMs > 3000) core->failures = 0;

    switch (core->g0.update(kbd::g0Down(), millis())) {
        case Click::Single: toggle(); break;
        case Click::Double: skip(true); break;
        case Click::Hold: skip(false); break;
        default: break;
    }

    uint32_t t = millis();
    if (core->dirty ? t - core->lastSave > 2000 : s.state == audio::State::Playing && t - core->lastSave > SAVE_EVERY_MS)
        saveNow();
}

} // namespace music
