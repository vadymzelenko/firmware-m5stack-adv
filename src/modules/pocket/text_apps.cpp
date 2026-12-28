#include "text_apps.h"
#include "fsops.h"
#include "logic/js_lang.h"
#include "logic/text_layout.h"
#include "shell.h"
#include "ui.h"
#include <algorithm>
#include <cstdio>
#include <fcntl.h>
#include <deque>
#include <memory>
#include <unistd.h>

using namespace gfx;

namespace {

constexpr int MARGIN = 2, TEXT_Y = ui::BODY_Y + 2;
Size textSize = M, codeSize = S; // kept until reboot

struct Metrics {
    Size size;
    int cells, cols, pitch, rows;
    static Metrics get(bool code = false) {
        Metrics m;
        m.size = code ? codeSize : textSize;
        m.cells = (W - MARGIN) / cellW(m.size);
        m.cols = m.cells - 1; // the extra cell holds the cursor or a trailing space
        m.pitch = cellH(m.size) + (m.size == L ? 1 : 2);
        m.rows = (H - TEXT_Y - ui::FOOTER_H) / m.pitch;
        return m;
    }
};

void nextTextSize(bool code = false) {
    Size &s = code ? codeSize : textSize;
    s = s == S ? M : s == M ? L : S;
}

// The caller blanks tabs by relying on the font: control codes are drawn as spaces.
void drawLine(const Metrics &m, int row, const char *s, size_t n, uint16_t fg, int cursorCol) {
    char buf[W / 6 * 4 + 1];
    n = std::min(n, sizeof(buf) - 1);
    memcpy(buf, s, n);
    buf[n] = 0;
    uint16_t bg = colors().bg;
    textMarked(MARGIN, TEXT_Y + row * m.pitch, buf, m.cells, m.size, fg, bg, cursorCol, cursorCol + (cursorCol >= 0));
}

// ---------------------------------------------------------------- viewer

class Pager {
public:
    bool open(const std::string &path) {
        _fd = ::open(path.c_str(), O_RDONLY);
        int64_t s = fsops::size(path);
        _size = s > 0 ? s : 0;
        _buf.reset(new char[WINDOW]);
        return _fd >= 0;
    }
    ~Pager() {
        if (_fd >= 0) close(_fd);
    }
    size_t size() const { return _size; }

    // Makes [pos, pos + need) available, returns a pointer to pos and the bytes that follow it.
    const char *at(size_t pos, size_t &avail, size_t need) {
        need = std::min(need, _size - pos);
        if (pos < _start || pos + need > _start + _len) {
            size_t from = pos > WINDOW / 3 ? pos - WINDOW / 3 : 0;
            from &= ~(size_t)511;
            _start = from;
            _len = 0;
            if (lseek(_fd, from, SEEK_SET) >= 0) {
                while (_len < WINDOW && from + _len < _size) {
                    ssize_t n = read(_fd, _buf.get() + _len, WINDOW - _len);
                    if (n <= 0) break;
                    _len += n;
                }
            }
        }
        if (pos >= _start + _len) {
            avail = 0;
            return "";
        }
        avail = _start + _len - pos;
        return _buf.get() + (pos - _start);
    }

    layout::Line line(size_t start, int cols) {
        size_t avail;
        const char *d = at(start, avail, LOOK);
        layout::Line l = layout::wrapLine(d, avail, 0, cols);
        l.start += start;
        l.end += start;
        l.next += start;
        l.last = l.next >= _size && l.last;
        return l;
    }
    // Start of the line above. Paragraphs longer than BACK bytes are wrapped from an arbitrary point.
    size_t above(size_t start, int cols) {
        if (!start) return 0;
        size_t from = start > BACK ? start - BACK : 0, avail;
        const char *d = at(from, avail, start - from);
        size_t n = std::min(avail, start - from);
        size_t p = n - 1; // skips the line feed that ends the previous line
        while (p > 0 && d[p - 1] != '\n') p--;
        if (p == 0 && from) while (p < n && utf8::isContinuation(d[p])) p++;
        size_t best = p;
        while (p < n) {
            best = p;
            layout::Line l = layout::wrapLine(d, n, p, cols);
            if (l.next <= p) break;
            p = l.next;
        }
        return from + best;
    }

private:
    static constexpr size_t WINDOW = 6144, LOOK = 512, BACK = 1536;
    int _fd = -1;
    size_t _size = 0, _start = 0, _len = 0;
    std::unique_ptr<char[]> _buf;
};

} // namespace

Closed textViewer(const std::string &path, Doc *doc) {
    Pager pager;
    if (!pager.open(path)) {
        ui::message("Cannot open the file");
        if (doc) *doc = Doc();
        return Closed::Done;
    }
    bool markdown = fsops::extension(path) == "md";
    size_t top = doc && doc->path == path && doc->top < pager.size() ? doc->top : 0;
    clear(colors().bg);
    ui::footer("arrows=scroll  Tab=size  Esc=back");
    while (true) {
        Metrics m = Metrics::get();
        Colors c = colors();
        size_t pos = top;
        bool end = pager.size() == 0;
        for (int r = 0; r < m.rows; r++) {
            if (end) {
                drawLine(m, r, "", 0, c.text, -1);
                continue;
            }
            layout::Line l = pager.line(pos, m.cols);
            size_t avail;
            const char *d = pager.at(l.start, avail, l.end - l.start + 1);
            size_t n = std::min(avail, l.end - l.start);
            if (n && d[n - 1] == '\r') n--;
            uint16_t fg = c.text;
            if (markdown && n) fg = d[0] == '#' ? c.accent : (d[0] == '>' || d[0] == '`') ? c.dim : c.text;
            drawLine(m, r, d, n, fg, -1);
            end = l.last || l.next >= pager.size();
            pos = l.next;
        }
        int used = m.rows * m.pitch;
        fill(0, TEXT_Y + used, W, H - ui::FOOTER_H - TEXT_Y - used, c.bg);
        int percent = pager.size() ? (int)((uint64_t)(end ? pager.size() : pos) * 100 / pager.size()) : 100;
        ui::header(fsops::baseName(path), std::to_string(percent) + "%");

        kbd::Event ev;
        while (!kbd::read(ev, 1000)) {}
        auto down = [&](int lines) {
            // stop when the last line is already visible
            for (int i = 0; i < lines && !end; i++) {
                top = pager.line(top, m.cols).next;
                layout::Line l = pager.line(pos, m.cols);
                end = l.last || l.next >= pager.size();
                pos = l.next;
            }
        };
        auto up = [&](int lines) {
            for (int i = 0; i < lines && top; i++) top = pager.above(top, m.cols);
        };
        switch (ev.nav()) {
            case kbd::Leave:
                if (doc) *doc = Doc{path, true, 0, top};
                return Closed::Left;
            case kbd::Esc:
            case kbd::Backspace:
                if (doc) *doc = Doc();
                return Closed::Done;
            case kbd::Up:
                if (ev.has(kbd::CTRL)) top = 0;
                else up(1);
                break;
            case kbd::Down:
                if (ev.has(kbd::CTRL)) {
                    top = pager.size();
                    up(m.rows);
                } else down(1);
                break;
            case kbd::Left: up(m.rows - 1); break;
            case kbd::Right: down(m.rows - 1); break;
            case kbd::Tab: nextTextSize(); break;
            case kbd::Char:
                if (ev.base == ' ') down(m.rows - 1);
                break;
            default: break;
        }
    }
}

// ---------------------------------------------------------------- editor

size_t textEditorLimit() {
    // The buffer is one block of RAM that needs a second one while it grows. Leave enough for the SD
    // driver and the rest of the system, also with music in the background.
    uint32_t heap = plat::freeHeap();
    size_t limit = heap > 40 * 1024 ? (heap - 28 * 1024) / 2 : 4096;
    return std::min<size_t>(limit, 32 * 1024);
}

namespace {

std::string clipboard; // shared by all windows
bool wholeLine = false; // copied without a selection: goes in above the line

constexpr size_t CLIPBOARD_MAX = 8192, UNDO_BYTES = 4096, UNDO_STEPS = 60;

class Editor {
public:
    Editor(const std::string &path, bool code) : _path(path), _code(code), _buf(textEditorLimit()) {}
    // False when the file cannot be edited
    bool load();
    Closed run(Doc *doc);
    bool savedAny = false, tooBig = false;

private:
    struct Change { // undoing puts `removed` in place of `inserted` bytes at `pos`
        size_t pos, inserted;
        std::string removed;
        bool typing;
    };

    bool save();
    bool replace(size_t from, size_t to, const char *s, size_t n, bool typing = false);
    void undo();

    // ---- selection
    bool selecting() const { return _anchor != NONE && _anchor != _buf.cursor; }
    size_t selFrom() const { return std::min(_anchor, _buf.cursor); }
    size_t selTo() const { return std::max(_anchor, _buf.cursor); }
    void copy(bool cut);
    void paste();

    // ---- keys
    void move(const kbd::Event &ev, kbd::Code code);
    void vertical(int lines);
    void typeText(const std::string &t);
    void newLine();
    void tab(bool back);
    void control(const kbd::Event &ev);
    void help();
    void find(bool again);
    std::string word() const;

    // ---- code
    void suggest(bool forced = false);
    bool accept();
    void check();
    void showIssue(size_t i);
    void runScript();

    // ---- drawing
    void draw(bool all);
    void drawPopup();
    void drawFooter();
    void goTo(size_t pos) {
        _buf.cursor = std::min(pos, _buf.size());
        _anchor = NONE;
    }

    static constexpr size_t NONE = (size_t)-1;
    std::string _path;
    bool _code;
    TextBuffer _buf;
    Metrics _m;
    layout::Line _cur{0, 0, 0, true};
    size_t _top = 0, _anchor = NONE;
    bool _dirty = false, _blink = true;
    int _wantCol = -1; // column kept while moving up and down
    std::string _notice; // shown once in place of the key hints
    std::deque<Change> _undo;
    size_t _undoBytes = 0;
    std::string _needle;

    std::vector<js::Suggestion> _list;
    size_t _wordStart = 0, _pick = 0, _pickTop = 0;
    bool _picked = false; // the arrows were used, so Enter accepts
    std::vector<js::Issue> _issues;
    bool _checked = false;
    int _curRow = 0;
};

bool Editor::load() {
    int64_t size = fsops::size(_path);
    if (size > (int64_t)_buf.limit()) {
        tooBig = true;
        return false;
    }
    if (size <= 0) return true;
    FILE *f = fopen(_path.c_str(), "rb");
    bool ok = f && _buf.reserve(size) && fread(_buf.raw(), 1, size, f) == (size_t)size;
    if (f) fclose(f);
    if (ok) _buf.setLoaded(size);
    return ok;
}

bool Editor::save() {
    if (!fsops::writeAll(_path, _buf.data(), _buf.size())) {
        ui::message("Saving failed. Check the SD card");
        return false;
    }
    _dirty = false;
    return savedAny = true;
}

bool Editor::replace(size_t from, size_t to, const char *s, size_t n, bool typing) {
    if (!_buf.reserve(_buf.size() - (to - from) + n)) {
        ui::message(_buf.size() + n > _buf.limit() ? "The file is full" : "Not enough memory", 1200);
        return false;
    }
    if (typing && from == to && !_undo.empty() && _undo.back().typing && _undo.back().pos + _undo.back().inserted == from) {
        _undo.back().inserted += n; // one step for a run of letters
    } else {
        _undo.push_back({from, n, std::string(_buf.data() + from, to - from), typing});
        _undoBytes += to - from;
        while (_undo.size() > UNDO_STEPS || (_undoBytes > UNDO_BYTES && !_undo.empty())) {
            _undoBytes -= _undo.front().removed.size();
            _undo.pop_front();
        }
    }
    _buf.erase(from, to);
    _buf.cursor = from;
    if (n) _buf.insert(s, n);
    _anchor = NONE;
    _wantCol = -1;
    _dirty = true;
    _checked = false;
    _issues.clear(); // positions have moved
    return true;
}

void Editor::undo() {
    if (_undo.empty()) {
        _notice = "Nothing to undo";
        return;
    }
    Change c = std::move(_undo.back());
    _undo.pop_back();
    _undoBytes -= c.removed.size();
    if (!replace(c.pos, c.pos + c.inserted, c.removed.data(), c.removed.size())) return;
    if (!_undo.empty()) { // the step made by replace() itself
        _undoBytes -= _undo.back().removed.size();
        _undo.pop_back();
    }
}

void Editor::copy(bool cut) {
    size_t from = _buf.cursor, to = from;
    if (selecting()) from = selFrom(), to = selTo();
    else { // like the big editors: without a selection the whole line
        from = layout::paragraphStart(_buf.data(), from);
        while (to < _buf.size() && _buf.data()[to] != '\n') to++;
        if (to < _buf.size()) to++;
    }
    if (to - from > CLIPBOARD_MAX) {
        ui::message("Too much to copy at once", 1500);
        return;
    }
    if (from == to) return;
    wholeLine = !selecting();
    clipboard.assign(_buf.data() + from, to - from);
    if (cut) replace(from, to, "", 0);
    _notice = cut ? "Cut" : "Copied";
}

void Editor::paste() {
    if (clipboard.empty()) {
        _notice = "The clipboard is empty";
        return;
    }
    size_t from = selecting() ? selFrom() : _buf.cursor, to = selecting() ? selTo() : _buf.cursor;
    if (from == to && wholeLine) {
        size_t line = layout::paragraphStart(_buf.data(), from);
        if (replace(line, line, clipboard.data(), clipboard.size())) _buf.cursor = from + clipboard.size();
    } else replace(from, to, clipboard.data(), clipboard.size());
}

// ---------------------------------------------------------------- keys

void Editor::vertical(int lines) {
    const char *d = _buf.data();
    int col = _wantCol >= 0 ? _wantCol : (int)utf8::length(d + _cur.start, _buf.cursor - _cur.start);
    layout::Line t = _cur;
    for (; lines < 0 && t.start > 0; lines++)
        t = layout::wrapLine(d, _buf.size(), layout::previousLine(d, _buf.size(), t.start, _m.cols), _m.cols);
    for (; lines > 0 && !t.last; lines--) t = layout::wrapLine(d, _buf.size(), t.next, _m.cols);
    size_t pos = t.start + utf8::offsetOf(d + t.start, t.end - t.start, col);
    if (pos >= t.next && !t.last && pos > t.start) pos = _buf.before(pos); // stay on this visual line
    _buf.cursor = pos;
    _wantCol = col;
}

void Editor::move(const kbd::Event &ev, kbd::Code code) {
    bool ctrl = ev.has(kbd::CTRL);
    if (ev.has(kbd::SHIFT_KEY)) {
        if (_anchor == NONE) _anchor = _buf.cursor;
    } else _anchor = NONE;
    switch (code) {
        case kbd::Up: vertical(ctrl ? -(_m.rows - 1) : -1); break;
        case kbd::Down: vertical(ctrl ? _m.rows - 1 : 1); break;
        case kbd::Left:
            _wantCol = -1;
            _buf.cursor = ctrl ? _cur.start : _buf.before(_buf.cursor);
            break;
        case kbd::Right:
            _wantCol = -1;
            if (ctrl) _buf.cursor = _cur.last || _cur.end < _cur.next ? _cur.end : _buf.before(_cur.end);
            else _buf.cursor = _buf.after(_buf.cursor);
            break;
        default: break;
    }
}

const char *closerOf(char c) {
    switch (c) {
        case '(': return ")";
        case '[': return "]";
        case '{': return "}";
        case '"': return "\"";
        case '\'': return "'";
        default: return nullptr;
    }
}

void Editor::typeText(const std::string &t) {
    size_t from = selecting() ? selFrom() : _buf.cursor, to = selecting() ? selTo() : _buf.cursor;
    if (_code && t.size() == 1) {
        const char *d = _buf.data();
        char c = t[0], next = to < _buf.size() ? d[to] : 0, prev = from ? d[from - 1] : 0;
        const char *closer = closerOf(c);
        if (from == to && next == c && strchr(")]}\"'", c)) { // the bracket is there already
            goTo(to + 1);
            return;
        }
        bool quote = c == '"' || c == '\'';
        bool room = !next || strchr(" \n)]},;", next);
        bool wordBefore = isalnum((unsigned char)prev) || prev == '_' || (quote && prev == c);
        if (closer && from == to && room && !(quote && wordBefore)) {
            if (replace(from, to, (t + closer).c_str(), 2)) _buf.cursor--;
            return;
        }
        if (c == '}') { // on a line of its own it belongs one step to the left
            size_t line = layout::paragraphStart(d, from);
            bool blank = std::all_of(d + line, d + from, [](char x) { return x == ' '; });
            if (blank && from - line >= 2) from -= 2;
        }
    }
    replace(from, to, t.data(), t.size(), true);
}

void Editor::newLine() {
    size_t from = selecting() ? selFrom() : _buf.cursor, to = selecting() ? selTo() : _buf.cursor;
    std::string s = "\n";
    size_t back = 0;
    if (_code) {
        const char *d = _buf.data();
        size_t line = layout::paragraphStart(d, from), indent = 0;
        while (line + indent < from && d[line + indent] == ' ') indent++;
        s.append(indent, ' ');
        size_t p = from;
        while (p > line && d[p - 1] == ' ') p--;
        char prev = p > line ? d[p - 1] : 0, next = to < _buf.size() ? d[to] : 0;
        if (prev == '{' || prev == '[' || prev == '(') {
            s += "  ";
            if (next == '}' || next == ']' || next == ')') { // the closing bracket gets its own line
                back = indent + 1;
                s += "\n" + std::string(indent, ' ');
            }
        }
    }
    if (replace(from, to, s.data(), s.size())) _buf.cursor -= back;
}

void Editor::tab(bool back) {
    const char *d = _buf.data();
    if (!back) {
        typeText("  ");
        return;
    }
    size_t line = layout::paragraphStart(d, _buf.cursor), at = _buf.cursor, n = 0;
    while (n < 2 && line + n < _buf.size() && d[line + n] == ' ') n++;
    if (n && replace(line, line + n, "", 0)) _buf.cursor = std::max(line, at - std::min(n, at - line));
}

std::string Editor::word() const {
    const char *d = _buf.data();
    if (selecting()) return std::string(d + selFrom(), std::min<size_t>(40, selTo() - selFrom()));
    return "";
}

void Editor::find(bool again) {
    if (!again || _needle.empty()) {
        std::string w = word();
        if (!w.empty() && w.find('\n') == std::string::npos) _needle = w;
        if (!ui::prompt("Find", _needle, 40) || _needle.empty()) return;
    }
    const char *d = _buf.data(), *end = d + _buf.size();
    auto same = [](char a, char b) { return tolower((unsigned char)a) == tolower((unsigned char)b); };
    const char *from = d + (again || selecting() ? std::min(_buf.size(), selecting() ? selTo() : _buf.cursor) : 0);
    const char *hit = std::search(from, end, _needle.begin(), _needle.end(), same);
    if (hit == end) hit = std::search(d, end, _needle.begin(), _needle.end(), same);
    if (hit == end) {
        _notice = "Not found";
        return;
    }
    _anchor = hit - d;
    _buf.cursor = _anchor + _needle.size();
    _wantCol = -1;
    _notice = "Ctrl+G = next";
}

void Editor::control(const kbd::Event &ev) {
    const char *d = _buf.data();
    switch (ev.base) {
        case 's':
            if (save()) _notice = "Saved";
            break;
        case 'z': undo(); break;
        case 'c': copy(false); break;
        case 'x': copy(true); break;
        case 'v': paste(); break;
        case 'a':
            _anchor = 0;
            _buf.cursor = _buf.size();
            break;
        case 'f': find(false); break;
        case 'g': find(true); break;
        case 'k': {
            size_t from = layout::paragraphStart(d, _buf.cursor), to = from;
            while (to < _buf.size() && d[to] != '\n') to++;
            if (to < _buf.size()) to++;
            if (to > from) replace(from, to, "", 0);
            break;
        }
        case 'h': help(); break;
        case 't': nextTextSize(_code); break;
        case ' ':
            if (_code) suggest(true);
            break;
        case 'e':
            if (!_code) break;
            check();
            if (_issues.empty()) _notice = "No errors found";
            else {
                size_t next = 0;
                while (next < _issues.size() && _issues[next].pos <= _buf.cursor) next++;
                showIssue(next % _issues.size());
            }
            break;
        case 'r':
            if (_code) runScript();
            break;
        default: break;
    }
}

void Editor::help() {
    static const char *text[] = {
        "Fn+; . , /     arrows  (+Shift select)",
        "Ctrl+; .       page up / down",
        "Ctrl+, /       line start / end",
        "Fn+Bksp        delete to the right",
        "Ctrl+C X V     copy, cut, paste",
        "Ctrl+Z  Ctrl+A undo, select all",
        "Ctrl+F  Ctrl+G find, find next",
        "Ctrl+K  Ctrl+S delete line, save",
        "Tab            text size",
        "Opt            EN / RU layout",
        "Fn+T U S ] '   \u0451 \u0491 \u0456 \u0457 \u0454 (RU layout)",
        nullptr,
    };
    static const char *code[] = {
        "Tab            complete or indent",
        "Ctrl+Space     show suggestions",
        "Ctrl+R         save and run",
        "Ctrl+E         next error",
        "Ctrl+Esc       the ` character",
        "Ctrl+T         text size",
        "Ctrl+C X V     copy, cut, paste",
        "Ctrl+Z  Ctrl+A undo, select all",
        "Ctrl+F  Ctrl+G find, find next",
        "Ctrl+K  Ctrl+S delete line, save",
        "Fn / Ctrl+; . , /   arrows / page",
        nullptr,
    };
    Colors c = colors();
    ui::header(_code ? "Code keys" : "Editor keys");
    ui::clearBody();
    const char **lines = _code ? code : text;
    for (int i = 0; lines[i]; i++) label(4, ui::BODY_Y + 2 + i * 9, lines[i], S, c.text, c.bg);
    ui::footer("any key = back");
    ui::waitKey();
    clear(c.bg);
}

// ---------------------------------------------------------------- code

void Editor::suggest(bool forced) {
    _pick = _pickTop = 0;
    _picked = false;
    _list.clear();
    if (_code && !selecting()) _list = js::complete(_buf.data(), _buf.size(), _buf.cursor, _wordStart, forced);
    if (forced && _list.empty()) _notice = "No suggestions here";
}

bool Editor::accept() {
    if (_pick >= _list.size()) return false;
    js::Suggestion s = _list[_pick];
    _list.clear();
    if (replace(_wordStart, _buf.cursor, s.insert.data(), s.insert.size())) _buf.cursor -= s.back;
    return true;
}

void Editor::check() {
    _checked = true;
    _issues.clear();
    std::vector<js::Issue> found = js::lint(_buf.data(), _buf.size());
    plat::ScriptError e;
    if (plat::checkScript(_buf.data(), _buf.size(), e)) {
        js::Issue i;
        i.pos = js::offsetOf(_buf.data(), _buf.size(), e.line, e.column);
        i.length = 1;
        i.text = e.text;
        // "classes are not supported" helps more than the parser's own message for the same place
        bool explained = std::any_of(found.begin(), found.end(), [&](const js::Issue &l) { return l.advice && l.pos <= i.pos; });
        if (!explained) _issues.push_back(i);
    }
    _issues.insert(_issues.end(), found.begin(), found.end());
    std::sort(_issues.begin(), _issues.end(), [](const js::Issue &a, const js::Issue &b) { return a.pos < b.pos; });
}

void Editor::showIssue(size_t i) {
    if (i >= _issues.size()) return;
    goTo(_issues[i].pos);
    _wantCol = -1;
}

void Editor::runScript() {
    if ((_dirty || !fsops::exists(_path)) && !save()) return;
    check();
    plat::ScriptError e;
    bool failed = plat::runScript(_path, e);
    clear(colors().bg);
    if (!failed) return;
    _issues.clear();
    js::Issue i;
    i.pos = js::offsetOf(_buf.data(), _buf.size(), e.line, e.column);
    i.length = 1;
    i.text = e.text;
    _issues.push_back(i);
    if (e.line > 0) showIssue(0);
}

// ---------------------------------------------------------------- drawing

void Editor::drawFooter() {
    Colors c = colors();
    char info[64];
    if (!_notice.empty()) {
        ui::footer(_notice.c_str());
        _notice.clear();
        return;
    }
    if (!_issues.empty()) { // the one under or after the cursor's line
        const js::Issue *show = &_issues[0];
        size_t line = layout::paragraphStart(_buf.data(), _buf.cursor);
        for (const js::Issue &i : _issues)
            if (i.pos >= line) {
                show = &i;
                break;
            }
        int n = 1 + (int)std::count(_buf.data(), _buf.data() + std::min(show->pos, _buf.size()), '\n');
        ui::footer("");
        std::string s = std::to_string(n) + ": " + show->text;
        label(3, H - ui::FOOTER_H + 2, ui::ellipsis(s, 39).c_str(), S, c.bad, c.bg);
        return;
    }
    if (_code) snprintf(info, sizeof(info), "^R=run  ^E=errors  ^H=help  Esc=close");
    else snprintf(info, sizeof(info), "Esc=exit ^S=save Ctrl+H=help %3u%%", (unsigned)(_buf.size() * 100 / _buf.limit()));
    ui::footer(info);
}

void Editor::draw(bool all) {
    Colors c = colors();
    const char *d = _buf.data();
    const size_t n = _buf.size();
    _m = Metrics::get(_code);
    _cur = layout::lineOf(d, n, _buf.cursor, _m.cols);
    if (all) { // keep the cursor line inside the window
        _top = layout::lineOf(d, n, std::min(_top, n), _m.cols).start;
        if (_cur.start < _top) _top = _cur.start;
        size_t probe = _cur.start;
        for (int i = 0; i < _m.rows - 1 && probe > _top; i++) probe = layout::previousLine(d, n, probe, _m.cols);
        if (probe > _top) _top = probe;
    }

    js::Lexer lexer(d, _code ? n : 0);
    js::Token token{js::Kind::Punct, 0, 0};
    bool more = _code && lexer.next(token);
    auto colorOf = [&](js::Kind k) -> uint16_t {
        switch (k) {
            case js::Kind::Keyword: return c.accent;
            case js::Kind::Api: return blend(c.accent, c.text, 130);
            case js::Kind::String: return blend(0x8F71, c.text, c.text ? 40 : 160);
            case js::Kind::Number: return blend(0x7DFF, c.text, c.text ? 40 : 160);
            case js::Kind::Comment: return c.dim;
            default: return c.text;
        }
    };
    size_t selA = selecting() ? selFrom() : NONE, selB = selecting() ? selTo() : NONE;

    layout::Line l{0, 0, _top, false};
    for (int r = 0; r < _m.rows; r++) {
        const int y = TEXT_Y + r * _m.pitch;
        if (l.last) {
            if (!all) break;
            drawLine(_m, r, "", 0, c.text, -1);
            fill(0, y + cellH(_m.size), W, _m.pitch - cellH(_m.size), c.bg);
            continue;
        }
        l = layout::wrapLine(d, n, l.next, _m.cols);
        bool here = l.start == _cur.start;
        if (here) _curRow = r;
        if (!all && !here) continue;

        char buf[W / 6 * 4 + 1];
        size_t bytes = std::min(l.end - l.start, sizeof(buf) - 1);
        memcpy(buf, d + l.start, bytes);
        buf[bytes] = 0;
        uint16_t fg[W / 6];
        std::fill(fg, fg + W / 6, c.text);
        int from = -1, to = -1, cell = 0, badFrom = -1, badTo = -1;
        for (size_t p = l.start; p < l.end && cell < _m.cells; cell++) {
            while (more && token.end <= p) more = lexer.next(token);
            if (more && p >= token.start) fg[cell] = colorOf(token.kind);
            for (const js::Issue &i : _issues)
                if (p >= i.pos && p < i.pos + std::max<size_t>(1, i.length)) {
                    if (badFrom < 0) badFrom = cell;
                    badTo = cell + 1;
                }
            if (p >= selA && p < selB) {
                if (from < 0) from = cell;
                to = cell + 1;
            }
            utf8::next(d, n, p);
        }
        for (const js::Issue &i : _issues) // the parser often stops at the end of a line
            if (badFrom < 0 && i.pos == l.end && (l.last || d[l.end] == '\n')) badFrom = cell, badTo = cell + 1;
        if (selA != NONE && selB > l.end && selA <= l.end && !l.last && l.end < l.next) { // selected line feed
            if (from < 0) from = cell;
            to = cell + 1;
        }
        if (here && !selecting() && _blink) {
            from = (int)utf8::length(d + l.start, _buf.cursor - l.start);
            to = from + 1;
        }
        textCells(MARGIN, y, buf, _m.cells, _m.size, fg, c.bg, from, to);
        int gap = y + cellH(_m.size), cw = cellW(_m.size);
        fill(0, gap, W, _m.pitch - cellH(_m.size), c.bg);
        if (badFrom >= 0) fill(MARGIN + badFrom * cw, gap, (std::min(badTo, _m.cells) - badFrom) * cw, 1, c.bad);
    }
    if (!all) return;
    int used = _m.rows * _m.pitch;
    fill(0, TEXT_Y - 1, W, 1, c.bg);
    const int edge = MARGIN + _m.cells * cellW(_m.size);
    fill(0, TEXT_Y, MARGIN, used, c.bg);
    fill(edge, TEXT_Y, W - edge, used, c.bg); // the list of suggestions may have been there
    fill(0, TEXT_Y + used, W, H - ui::FOOTER_H - TEXT_Y - used, c.bg);
    std::string right = ui::cyrillic ? "RU" : "EN";
    if (_code) {
        size_t line = layout::paragraphStart(d, _buf.cursor);
        right = std::to_string(1 + std::count(d, d + line, '\n')) + ":" + std::to_string(1 + utf8::length(d + line, _buf.cursor - line)) +
                (ui::cyrillic ? " RU" : "");
    }
    ui::header((_dirty ? "*" : "") + fsops::baseName(_path), right);
    drawFooter();
    drawPopup();
}

void Editor::drawPopup() {
    if (_list.empty()) return;
    Colors c = colors();
    constexpr int ROWS = 5, ROW = 11;
    const int rows = std::min<int>(ROWS, _list.size());
    if (_pick < _pickTop) _pickTop = _pick;
    if (_pick >= _pickTop + rows) _pickTop = _pick - rows + 1;
    size_t cells = 8;
    for (const js::Suggestion &s : _list) cells = std::max(cells, s.label.size());
    cells = std::min<size_t>(cells, 36);
    const int w = (int)cells * 6 + 10, h = rows * ROW + 4;
    int col = (int)utf8::length(_buf.data() + _cur.start, std::max(_wordStart, _cur.start) - _cur.start);
    int x = std::max(0, std::min(MARGIN + col * cellW(_m.size) - 5, W - w));
    int y = TEXT_Y + (_curRow + 1) * _m.pitch + 1;
    if (y + h > H) y = std::max(ui::BODY_Y, TEXT_Y + _curRow * _m.pitch - h - 1);
    box(x, y, w, h, 4, c.panel, c.accent, c.bg);
    for (int i = 0; i < rows; i++) {
        size_t k = _pickTop + i;
        const std::string &s = _list[k].label;
        bool on = k == _pick;
        uint16_t bg = on ? c.accent : c.panel, fg = on ? c.onAccent : c.text;
        int ry = y + 2 + i * ROW;
        fill(x + 2, ry, w - 4, ROW, bg);
        size_t name = std::min(s.find('('), s.size());
        label(x + 5, ry + 2, ui::ellipsis(s.substr(0, name), cells).c_str(), S, fg, bg);
        if (name < cells && name < s.size())
            label(x + 5 + (int)name * 6, ry + 2, ui::ellipsis(s.substr(name), cells - name).c_str(), S, on ? c.onAccent : c.dim, bg);
    }
}

// ---------------------------------------------------------------- main loop

Closed Editor::run(Doc *doc) {
    if (doc && doc->path == _path) {
        _buf.cursor = std::min(doc->cursor, _buf.size());
        while (_buf.cursor && utf8::isContinuation(_buf.data()[_buf.cursor])) _buf.cursor--;
        _top = doc->top;
    } else if (!_code) _buf.cursor = _buf.size(); // continue where the text ends
    clear(colors().bg);
    uint32_t lastKey = millis();
    bool redraw = true;
    while (true) {
        draw(redraw);
        redraw = false;

        kbd::Event ev;
        if (!kbd::read(ev, 500)) {
            _blink = !_blink;
            if (_code && !_checked && _list.empty()) {
                check();
                redraw = true;
            }
            if (_dirty && millis() - lastKey > 60000) { // quiet autosave
                save();
                redraw = true;
            }
            continue;
        }
        _blink = redraw = true;
        lastKey = millis();

        bool ctrl = ev.has(kbd::CTRL), typing = false;
        kbd::Code code = ctrl ? ev.nav() : ev.code;
        switch (code) {
            case kbd::Leave:
                _list.clear();
                if (_dirty) save(); // the window stays open, nothing must get lost
                if (doc) *doc = Doc{_path, false, _buf.cursor, _top};
                return Closed::Left;
            case kbd::Esc:
                if (_code && ev.has(kbd::CTRL)) { // Esc sits on the key of this character
                    replace(_buf.cursor, _buf.cursor, "`", 1);
                    break;
                }
                if (!_list.empty()) break; // closes the list below
                if (selecting()) {
                    _anchor = NONE;
                    break;
                }
                if (_dirty) {
                    int pick = ui::menu("Save changes?", {"Save", "Don't save", "Keep editing"});
                    if (pick != 1 && (pick != 0 || !save())) {
                        clear(colors().bg);
                        break;
                    }
                }
                if (doc) *doc = Doc();
                return Closed::Done;
            case kbd::Up:
            case kbd::Down:
                if (!_list.empty() && !ctrl) {
                    _picked = true;
                    size_t n = _list.size();
                    _pick = (_pick + (code == kbd::Down ? 1 : n - 1)) % n;
                    continue;
                }
                move(ev, code);
                break;
            case kbd::Left:
            case kbd::Right: move(ev, code); break;
            case kbd::Enter:
                if (!(_picked && accept())) newLine();
                break;
            case kbd::Backspace: {
                size_t at = _buf.cursor;
                if (selecting()) replace(selFrom(), selTo(), "", 0);
                else if (ev.has(kbd::FN)) {
                    if (at < _buf.size()) replace(at, _buf.after(at), "", 0);
                } else if (at) {
                    const char *d = _buf.data(), *closer = _code ? closerOf(d[at - 1]) : nullptr;
                    bool pair = closer && at < _buf.size() && d[at] == *closer; // "()" goes together
                    replace(_buf.before(at), pair ? at + 1 : at, "", 0);
                    typing = !_list.empty();
                }
                break;
            }
            case kbd::Tab:
                if (!_code || ev.has(kbd::FN)) nextTextSize(_code);
                else if (ev.has(kbd::SHIFT_KEY)) tab(true);
                else if (!accept()) tab(false);
                break;
            case kbd::Opt: ui::cyrillic = !ui::cyrillic; break;
            case kbd::Char: {
                if (ctrl) {
                    _list.clear();
                    control(ev);
                    if (ev.base == ' ') continue; // the list has just been opened
                    break;
                }
                std::string t = ui::typed(ev);
                if (t.empty()) break;
                typeText(t);
                typing = true;
                break;
            }
            default: break;
        }
        if (typing) suggest();
        else _list.clear();
    }
}

} // namespace

static Closed edit(const std::string &path, Doc *doc, bool code) {
    std::unique_ptr<Editor> e(new Editor(path, code));
    if (e->load()) return e->run(doc);
    if (!e->tooBig) {
        ui::message("Cannot read the file");
        if (doc) *doc = Doc();
        return Closed::Done;
    }
    e.reset();
    ui::message("The file is too big to edit, opening it for reading", 2500);
    return textViewer(path, doc);
}

Closed textEditor(const std::string &path, Doc *doc) { return edit(path, doc, false); }
Closed codeEditor(const std::string &path, Doc *doc) { return edit(path, doc, true); }
