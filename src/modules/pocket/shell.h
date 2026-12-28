#pragma once
// Desktop, open windows and the keys that work everywhere.
//
// Apps are plain blocking functions. "Several windows" means: when another app is asked for, every
// kbd::read() returns kbd::Leave, the app saves where it was in its own session and returns. Opened
// again, it continues from there. Only one app needs its memory at a time; music plays in a task.
#include "core/kbd_events.h"
#include "gfx.h"
#include <string>
#include <vector>

namespace shell {

struct App {
    std::string id, name;
    gfx::Icon icon = gfx::Icon::None;
    void (*close)() = nullptr; // drops the session of a window, nullptr: the app never stays open
};

constexpr const char *DESKTOP = "";
constexpr const char *WINDOWS = "?";

void setApps(std::vector<App> apps);
const App *app(const std::string &id);

// ---- windows, the last used one first
struct Window {
    std::string id, title;
};
void opened(const char *id, const std::string &title); // also updates the title
void closed(const char *id);
const std::vector<Window> &windows();

// ---- changing apps
void leaveTo(const std::string &id);
bool leaving();
void lockKeys(bool on); // pocket mode: the global keys are dead too
bool takeTarget(std::string &id); // the app that was asked for, clears the request

// Looks at every key first. True when the key was a global one and the app must not see it.
bool globalKey(const kbd::Event &ev);

// ---- screens. Both return the id of the chosen app.
std::string desktop();
std::string windowSwitcher();

void statusBar(const std::string &title);
void updateStatusBar(); // redraws only when something has changed

} // namespace shell
