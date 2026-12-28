#include "kbd_events.h"
#include "display.h"
#include "modules/pocket/shell.h"
#include <Keyboard.h>
#include <globals.h>

extern bool fn_key_pressed;
extern bool shift_key_pressed;
extern bool caps_lock;

namespace kbd {

static constexpr uint32_t REPEAT_START_MS = 380;
static constexpr uint32_t REPEAT_MS = 65;

static QueueHandle_t queue = nullptr;
static volatile int captures = 0;
static volatile bool g0 = false;
static uint8_t mods = 0;
static volatile bool alt = false; // unlike mods it survives the change from one app to the next
static Event held;
static uint8_t heldRow = 0xFF, heldCol = 0xFF;
static uint32_t nextRepeat = 0;

bool capturing() { return captures > 0; }
bool g0Down() { return g0; }
bool altDown() { return alt; }
void setAlt(bool down) { alt = down; }

static void resetState() {
    mods = 0;
    heldRow = heldCol = 0xFF;
    if (queue) xQueueReset(queue);
}

static void clearClassicFlags() {
    NextPress = PrevPress = UpPress = DownPress = SelPress = EscPress = false;
    AnyKeyPress = NextPagePress = PrevPagePress = SerialCmdPress = false;
    KeyStroke.Clear();
}

static void setCaptures(int n) {
    inputLock();
    uint8_t kept = n > 0 && captures > 0 ? mods : 0; // still held while one app follows another
    captures = n;
    resetState();
    mods = kept;
    clearClassicFlags();
    inputUnlock();
}

Capture::Capture() {
    if (!queue) queue = xQueueCreate(24, sizeof(Event));
    setCaptures(captures + 1);
}
Capture::~Capture() { setCaptures(captures - 1); }

Release::Release() : _saved(captures) { setCaptures(0); }
Release::~Release() { setCaptures(_saved); }

void flush() {
    if (queue) xQueueReset(queue);
}

static uint8_t modifierOf(uint8_t row, uint8_t col) {
    if (row == 2 && col == 0) return FN;
    if (row == 2 && col == 1) return SHIFT_KEY;
    if (row == 3 && col == 0) return CTRL;
    if (row == 3 && col == 1) return OPT_KEY;
    if (row == 3 && col == 2) return ALT;
    return 0;
}

static Event translate(uint8_t row, uint8_t col, uint8_t mods) {
    Event ev;
    ev.mods = mods;
    const KeyValue_t &k = _key_value_map[row][col];
    if (modifierOf(row, col) == OPT_KEY) ev.code = Opt;
    else if (col == 13 && row == 0) ev.code = Backspace;
    else if (col == 13 && row == 2) ev.code = Enter;
    else if (col == 0 && row == 1) ev.code = Tab;
    else {
        ev.base = k.value_first;
        bool letter = ev.base >= 'a' && ev.base <= 'z';
        bool upper = (mods & SHIFT_KEY) ? !(letter && caps_lock) : (letter && caps_lock);
        ev.ch = upper ? k.value_second : k.value_first;
        ev.code = Char;
        if (ev.base == '`' && !(mods & SHIFT_KEY)) ev.code = Esc;
        else if (mods & FN) {
            Event plain = ev;
            Code n = plain.nav();
            if (n != Char) ev.code = n;
        }
    }
    return ev;
}

bool globalKey(uint8_t row, uint8_t col) {
    if (row > 3 || col > 13 || modifierOf(row, col)) return false;
    return shell::globalKey(translate(row, col, ALT));
}

void pushKey(uint8_t row, uint8_t col, bool pressed) {
    if (row > 3 || col > 13) return;
    uint8_t mod = modifierOf(row, col);
    if (mod) {
        if (mod == ALT) alt = pressed;
        if (pressed) mods |= mod;
        else mods &= ~mod;
        // Keep the classic state in step so no modifier is stuck once the capture ends.
        fn_key_pressed = mods & FN;
        shift_key_pressed = mods & SHIFT_KEY;
        if (pressed && (mods & FN) && (mods & SHIFT_KEY)) caps_lock = !caps_lock;
        if (pressed && mod != OPT_KEY) wakeUpScreen();
        if (!pressed || mod != OPT_KEY) return;
    }
    if (!pressed) {
        if (row == heldRow && col == heldCol) heldRow = heldCol = 0xFF;
        return;
    }
    if (wakeUpScreen()) return; // this press only turned the screen on

    Event ev = translate(row, col, mods);
    xQueueSend(queue, &ev, 0);

    if (ev.code == Enter || ev.code == Esc || ev.code == Opt) return;
    held = ev;
    held.mods |= REPEAT;
    heldRow = row;
    heldCol = col;
    nextRepeat = millis() + REPEAT_START_MS;
}

void pushG0(bool down) {
    g0 = down;
    if (down) wakeUpScreen();
}

void tick() {
    if (heldRow == 0xFF || (int32_t)(millis() - nextRepeat) < 0) return;
    nextRepeat = millis() + REPEAT_MS;
    // Never build a backlog: a slow screen must stop scrolling when the key is released.
    if (uxQueueMessagesWaiting(queue) == 0) xQueueSend(queue, &held, 0);
}

// Navigation sent over serial or from the WebUI remote only sets the classic flags.
static bool readRemote(Event &ev) {
    if (!SerialCmdPress) return false;
    Code c = None;
    if (SelPress) c = Enter;
    else if (EscPress) c = Esc;
    else if (UpPress || PrevPress) c = Up;
    else if (DownPress || NextPress) c = Down;
    else if (PrevPagePress) c = Left;
    else if (NextPagePress) c = Right;
    if (c == None) return false;
    inputLock();
    clearClassicFlags();
    inputUnlock();
    ev = Event();
    ev.code = c;
    return true;
}

bool read(Event &ev, uint32_t waitMs) {
    uint32_t start = millis();
    while (true) {
        // Polling (waitMs = 0) is done by long jobs looking for Esc: they are not interrupted
        if (waitMs && shell::leaving()) {
            ev = Event();
            ev.code = Leave;
            return true;
        }
        uint32_t elapsed = millis() - start;
        if (!readRaw(ev, elapsed >= waitMs ? 0 : waitMs - elapsed)) return false;
        if (!shell::globalKey(ev)) return true;
    }
}

bool readRaw(Event &ev, uint32_t waitMs) {
    uint32_t start = millis();
    while (true) {
        if (readRemote(ev)) return true;
        uint32_t elapsed = millis() - start;
        uint32_t slice = elapsed >= waitMs ? 0 : min<uint32_t>(waitMs - elapsed, 20);
        if (xQueueReceive(queue, &ev, pdMS_TO_TICKS(slice)) == pdTRUE) return true;
        if (!slice) return false;
    }
}

} // namespace kbd
