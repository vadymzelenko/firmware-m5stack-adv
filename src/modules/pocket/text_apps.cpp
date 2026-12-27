#include "text_apps.h"
#include "fsops.h"
#include "logic/text_layout.h"
#include "ui.h"
#include <algorithm>
#include <cstdio>
#include <fcntl.h>
#include <memory>
#include <unistd.h>

using namespace gfx;

namespace {

constexpr int MARGIN = 2, TEXT_Y = ui::BODY_Y + 2;
Size textSize = M; // shared by viewer and editor, kept until reboot

struct Metrics {
    Size size;
    int cells, cols, pitch, rows;
    static Metrics get() {
        Metrics m;
        m.size = textSize;
        m.cells = (W - MARGIN) / cellW(m.size);
        m.cols = m.cells - 1; // the extra cell holds the cursor or a trailing space
        m.pitch = cellH(m.size) + (m.size == L ? 1 : 2);
        m.rows = (H - TEXT_Y - ui::FOOTER_H) / m.pitch;
        return m;
    }
};

void nextTextSize() { textSize = textSize == S ? M : textSize == M ? L : S; }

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

void textViewer(const std::string &path) {
    Pager pager;
    if (!pager.open(path)) {
        ui::message("Cannot open the file");
        return;
    }
    bool markdown = fsops::extension(path) == "md";
    size_t top = 0;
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
            case kbd::Esc:
            case kbd::Backspace: return;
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
            case kbd::Tab: {
                nextTextSize();
                break;
            }
            case kbd::Char:
                if (ev.base == ' ') down(m.rows - 1);
                break;
            default: break;
        }
    }
}

// ---------------------------------------------------------------- editor

size_t textEditorLimit() {
    // The buffer is one block of RAM; leave enough for the SD driver and the rest of the system.
    uint32_t heap = plat::freeHeap();
    size_t limit = heap > 70 * 1024 ? (heap - 60 * 1024) / 2 : 4096;
    return std::min<size_t>(limit, 32 * 1024);
}

namespace {

void editorHelp() {
    static const char *lines[] = {
        "Fn + ; . , /    arrows",
        "Ctrl + ; .      page up / down",
        "Ctrl + , /      line start / end",
        "Fn + Bksp       delete to the right",
        "Ctrl + K        delete the line",
        "Opt             EN / RU layout",
        "Fn + T U S ] '  \u0451 \u0491 \u0456 \u0457 \u0454 (RU layout)",
        "Tab             text size",
        "Ctrl + S        save",
        "Esc             save and exit",
    };
    Colors c = colors();
    ui::header("Editor keys");
    ui::clearBody();
    for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); i++)
        label(4, ui::BODY_Y + 3 + i * 10, lines[i], S, c.text, c.bg);
    ui::footer("any key = back");
    kbd::Event ev;
    while (!kbd::read(ev, 1000)) {}
}

} // namespace

bool textEditor(const std::string &path) {
    TextBuffer buf(textEditorLimit());
    int64_t fileSize = fsops::size(path);
    if (fileSize > (int64_t)buf.limit()) {
        ui::message("The file is too big to edit, opening it for reading", 2500);
        textViewer(path);
        return false;
    }
    if (fileSize > 0) {
        FILE *f = fopen(path.c_str(), "rb");
        bool ok = f && buf.reserve(fileSize) && fread(buf.raw(), 1, fileSize, f) == (size_t)fileSize;
        if (f) fclose(f);
        if (!ok) {
            ui::message("Cannot read the file");
            return false;
        }
        buf.setLoaded(fileSize);
        buf.cursor = buf.size(); // continue where the text ends
    }

    std::string name = fsops::baseName(path);
    size_t top = 0;
    bool dirty = false, savedAny = false, redraw = true, blink = true;
    const char *notice = nullptr; // shown once in place of the key hints
    int wantCol = -1; // column kept while moving up and down
    uint32_t lastKey = millis();
    clear(colors().bg);

    auto save = [&]() {
        if (!fsops::writeAll(path, buf.data(), buf.size())) {
            ui::message("Saving failed. Check the SD card");
            return false;
        }
        dirty = false;
        savedAny = true;
        return true;
    };

    while (true) {
        Metrics m = Metrics::get();
        const char *d = buf.data();
        layout::Line cur = layout::lineOf(d, buf.size(), buf.cursor, m.cols);
        if (redraw) {
            // Keep the cursor line inside the window
            top = layout::lineOf(d, buf.size(), std::min(top, buf.size()), m.cols).start;
            if (cur.start < top) top = cur.start;
            size_t probe = cur.start;
            for (int i = 0; i < m.rows - 1 && probe > top; i++) probe = layout::previousLine(d, buf.size(), probe, m.cols);
            if (probe > top) top = probe;
        }
        Colors c = colors();
        layout::Line l{0, 0, top, false};
        for (int r = 0; r < m.rows; r++) {
            if (l.last) {
                if (redraw) drawLine(m, r, "", 0, c.text, -1);
                continue;
            }
            l = layout::wrapLine(d, buf.size(), l.next, m.cols);
            bool here = l.start == cur.start;
            if (!redraw && !here) continue;
            int col = here && blink ? (int)utf8::length(d + l.start, buf.cursor - l.start) : -1;
            drawLine(m, r, d + l.start, l.end - l.start, c.text, col);
        }
        if (redraw) {
            int used = m.rows * m.pitch;
            fill(0, TEXT_Y + used, W, H - ui::FOOTER_H - TEXT_Y - used, c.bg);
            ui::header((dirty ? "*" : "") + name, ui::cyrillic ? "RU" : "EN");
            char info[48];
            snprintf(
                info,
                sizeof(info),
                "Esc=exit ^S=save Ctrl+H=help %3u%%",
                (unsigned)(buf.size() * 100 / buf.limit())
            );
            ui::footer(notice ? notice : info);
            notice = nullptr;
        }
        redraw = false;

        kbd::Event ev;
        if (!kbd::read(ev, 500)) {
            blink = !blink;
            if (dirty && millis() - lastKey > 60000) { // quiet autosave
                save();
                redraw = true;
            }
            continue;
        }
        blink = true;
        redraw = true;
        lastKey = millis();

        auto vertical = [&](int lines) {
            int col = wantCol >= 0 ? wantCol : (int)utf8::length(d + cur.start, buf.cursor - cur.start);
            layout::Line t = cur;
            for (; lines < 0 && t.start > 0; lines++)
                t = layout::wrapLine(d, buf.size(), layout::previousLine(d, buf.size(), t.start, m.cols), m.cols);
            for (; lines > 0 && !t.last; lines--) t = layout::wrapLine(d, buf.size(), t.next, m.cols);
            size_t pos = t.start + utf8::offsetOf(d + t.start, t.end - t.start, col);
            if (pos >= t.next && !t.last && pos > t.start) pos = buf.before(pos); // stay on this visual line
            buf.cursor = pos;
            wantCol = col;
        };
        auto edited = [&](bool ok) {
            wantCol = -1;
            if (ok) dirty = true;
        };

        kbd::Code code = ev.has(kbd::CTRL) ? ev.nav() : ev.code;
        bool ctrl = ev.has(kbd::CTRL);
        switch (code) {
            case kbd::Esc:
                if (dirty) {
                    int pick = ui::menu("Save changes?", {"Save", "Don't save", "Keep editing"});
                    if (pick == 1) return savedAny;
                    if (pick != 0 || !save()) {
                        clear(colors().bg);
                        break;
                    }
                }
                return savedAny;
            case kbd::Up: vertical(ctrl ? -(m.rows - 1) : -1); break;
            case kbd::Down: vertical(ctrl ? m.rows - 1 : 1); break;
            case kbd::Left:
                wantCol = -1;
                buf.cursor = ctrl ? cur.start : buf.before(buf.cursor);
                break;
            case kbd::Right:
                wantCol = -1;
                if (ctrl) buf.cursor = cur.last || cur.end < cur.next ? cur.end : buf.before(cur.end);
                else buf.cursor = buf.after(buf.cursor);
                break;
            case kbd::Enter: edited(buf.insert("\n", 1)); break;
            case kbd::Backspace: edited(ev.has(kbd::FN) ? buf.del() : buf.backspace()); break;
            case kbd::Tab: nextTextSize(); break;
            case kbd::Opt: ui::cyrillic = !ui::cyrillic; break;
            case kbd::Char: {
                if (ctrl) {
                    if (ev.base == 's') notice = save() ? "Saved" : nullptr;
                    else if (ev.base == 'k') {
                        size_t from = layout::paragraphStart(d, buf.cursor), to = from;
                        while (to < buf.size() && d[to] != '\n') to++;
                        if (to < buf.size()) to++;
                        if (to > from) {
                            buf.erase(from, to);
                            edited(true);
                        }
                    } else if (ev.base == 'h') {
                        editorHelp();
                        clear(colors().bg);
                    }
                    break;
                }
                std::string t = ui::typed(ev);
                if (t.empty()) break;
                if (buf.insert(t.data(), t.size())) edited(true);
                else ui::message("The note is full", 1200);
                break;
            }
            default: break;
        }
    }
}
