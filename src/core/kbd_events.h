#ifndef __KBD_EVENTS_H__
#define __KBD_EVENTS_H__
// Raw keyboard events for full screen apps (editor, file manager, player).
// Bruce's own input model only exposes "Prev/Next/Sel" flags plus the last key stroke, which loses
// keys while typing fast. While an app holds a kbd::Capture, every key press is queued instead and
// the classic flags stay untouched. Dialogs that still use the classic model run inside kbd::Release.
#include <stdint.h>

namespace kbd {

enum Code : uint8_t {
    None,
    Char, // ch = character with Shift/Caps applied, base = key without modifiers
    Enter,
    Backspace,
    Tab,
    Esc, // the ` key
    Opt,
    Up, // arrows: Fn + ; , . / (see Event::nav() for lists, where Fn is not needed)
    Down,
    Left,
    Right,
    Leave, // another app was asked for: save and return (see modules/pocket/shell.h)
};

enum Mods : uint8_t { FN = 1, SHIFT_KEY = 2, CTRL = 4, ALT = 8, OPT_KEY = 16, REPEAT = 32 };

struct Event {
    Code code = None;
    char ch = 0;
    char base = 0;
    uint8_t mods = 0;

    bool has(uint8_t m) const { return mods & m; }
    // For screens without text input: ; , . / work as arrows without Fn.
    Code nav() const {
        if (code != Char) return code;
        switch (base) {
            case ';': return Up;
            case '.': return Down;
            case ',': return Left;
            case '/': return Right;
            default: return Char;
        }
    }
};

// Waits up to waitMs for the next event. Keys that work everywhere (Alt + ...) are handled inside.
bool read(Event &ev, uint32_t waitMs);
// The same without the global keys.
bool readRaw(Event &ev, uint32_t waitMs);
void flush();
// Level of the side button (G0).
bool g0Down();
bool altDown();

struct Capture {
    Capture();
    ~Capture();
};
struct Release {
    Release();
    ~Release();

private:
    int _saved;
};

// ---- called by the board's InputHandler ----
bool capturing();
void pushKey(uint8_t row, uint8_t col, bool pressed);
void pushG0(bool down);
void tick(); // key repeat
void setAlt(bool down);
// Alt + this key while a classic app has the keyboard. True when it was a global key.
bool globalKey(uint8_t row, uint8_t col);

} // namespace kbd
#endif
