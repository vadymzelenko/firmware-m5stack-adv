#pragma once
#include "modules/pocket/audio_engine.h"
#include "modules/pocket/gfx.h"
#include "modules/pocket/plat.h"
#include <functional>
#include <map>
#include <string>

extern std::string sdRoot;          // directory that plays the role of the card
extern bool screenOn;
extern bool radiosFreed;
extern uint32_t heapFree; // what the platform reports
extern bool wifiIsOn;
extern bool altHeld; // the Alt key is down
extern std::string ranScript;
extern plat::ScriptError scriptResult; // what the next script "ends" with, no text: fine
extern bool realParser;
extern std::map<std::string, std::string> nvs;

// ---- fake audio
struct FakeAudio {
    std::string path;
    int plays = 0, volume = -1;
    audio::Status status{audio::State::Idle, 0, 0, 0};
    uint32_t trackMs = 200000;
    std::string failOn; // tracks containing this text fail
    bool open = false;
};
extern FakeAudio fake;

// ---- script: each step runs when the app asks for the next key
void at(const std::function<void()> &fn); // called between keys
void wait(uint32_t ms);                   // no key for this long
void key(kbd::Code code, uint8_t mods = 0);
void ch(char c, uint8_t mods = 0);        // unshifted key
void typeText(const std::string &ascii);  // English layout
void g0(uint32_t downMs);                 // press of the side button
void run(const std::function<void()> &app, const char *name); // fails when the script runs dry

void shot(const std::string &file); // PNG of the screen, now
void shotLater(const std::string &file);

extern int failures;
#define CHECK(cond)                                                                                          \
    do {                                                                                                     \
        if (!(cond)) {                                                                                       \
            failures++;                                                                                      \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                           \
        }                                                                                                    \
    } while (0)
#define CHECK_EQ(a, b)                                                                                       \
    do {                                                                                                     \
        auto va = (a);                                                                                       \
        auto vb = (b);                                                                                       \
        if (!(va == vb)) {                                                                                   \
            failures++;                                                                                      \
            std::cout << "FAIL " << __FILE__ << ":" << __LINE__ << ": " << #a << " = [" << va                \
                      << "], expected [" << vb << "]\n";                                                     \
        }                                                                                                    \
    } while (0)
