#pragma once
// Small widget set for the pocket apps: header, footer, paged list, dialogs. Keyboard driven.
#include "gfx.h"
#include "plat.h"
#include <cstring>
#include <functional>
#include <memory>
#include <strings.h>
#include <string>
#include <vector>

namespace ui {

constexpr int HEADER_H = 16;
constexpr int FOOTER_H = 11;
constexpr int ROW_H = 15;
constexpr int BODY_Y = HEADER_H + 1;
constexpr int LIST_ROWS = (gfx::H - BODY_Y - FOOTER_H) / ROW_H;

void header(const std::string &title, const std::string &right = "");
void footer(const char *hints);
void clearBody();

struct Row {
    std::string text;
    std::string right;  // short text aligned to the right edge
    char icon = 0;      // 'd' folder, 'f' file, 't' text, 'm' music, '>' playing, '+' action, 0 none
    bool marked = false;
    bool dim = false; // cannot be chosen
};

// Virtual list: only the visible rows are ever requested, so it can show thousands of entries.
class List {
public:
    using Provider = std::function<void(size_t index, Row &row)>;

    List(size_t count, Provider provider) : _provider(std::move(provider)), _count(count) {}

    size_t selected = 0;

    void setCount(size_t count);
    size_t count() const { return _count; }
    // Handles arrows, paging and first letter jump is left to the caller. True when consumed.
    bool handle(const kbd::Event &ev);
    void draw(bool all = true);
    void animate(); // scrolls a long selected name, call it while idle

private:
    void drawRow(int line, bool selectedRow);
    Provider _provider;
    size_t _count;
    size_t _top = 0;
    size_t _drawnTop = (size_t)-1, _drawnSel = (size_t)-1;
    uint32_t _selectedAt = 0, _lastStep = 0;
    int _shift = 0;
};

// Called while a dialog waits for a key. Returning true closes the dialog as if Esc was pressed.
extern std::function<bool()> onWait;
kbd::Event waitKey();

// Popup menu. Returns the chosen index or -1. Letters 1..9 pick an entry directly.
int menu(const std::string &title, const std::vector<std::string> &items, int selected = 0);
// Yes / no question, "No" is preselected. detail may be empty.
bool confirm(const std::string &question, const std::string &detail, const char *yes);
struct Input {
    const char *allowed = nullptr; // nullptr: everything
    bool mask = false;             // password: hidden until Tab is pressed
};
// Single line input with Cyrillic support. False when cancelled.
bool prompt(const std::string &title, std::string &value, size_t maxBytes = 100, const Input &rules = Input());
// Message that stays until a key is pressed (timeoutMs = 0) or the time is over.
void message(const std::string &text, uint32_t timeoutMs = 0);
// Progress box, percent < 0 draws only the text. Returns false when Esc was pressed.
bool progress(const std::string &title, const std::string &detail, int percent);
void progressReset();

// Keyboard layout shared by every text field.
extern bool cyrillic;
// Text produced by a key event in the current layout, empty when it is not text.
std::string typed(const kbd::Event &ev);

std::string fileSize(uint64_t bytes);
std::string ellipsis(const std::string &s, size_t cells);
std::vector<std::string> wrap(const std::string &s, size_t cells, size_t maxLines);

// What a script printed: the last lines, or a page that scrolls until another key is pressed.
void console(const std::string &text, const char *hints);
void consolePage(const std::string &text, const char *hints);

} // namespace ui
