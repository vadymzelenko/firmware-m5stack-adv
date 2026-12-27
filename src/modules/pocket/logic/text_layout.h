#pragma once
// Soft wrapping and the edit buffer used by the notes editor and the text viewer.
#include "utf8.h"
#include <cstdlib>

namespace layout {

struct Line {
    size_t start; // first byte
    size_t end;   // one past the last visible byte
    size_t next;  // start of the following line
    bool last;    // nothing follows
};

// Breaks at spaces when possible. A line holds up to `cols` characters plus one trailing space.
inline Line wrapLine(const char *d, size_t len, size_t start, int cols) {
    size_t i = start, afterSpace = 0;
    for (int col = 0;; col++) {
        if (i >= len) return {start, len, len, true};
        if (d[i] == '\n') return {start, i, i + 1, false};
        if (col >= cols) {
            if (d[i] == ' ') {
                if (i + 1 < len && d[i + 1] == '\n') return {start, i + 1, i + 2, false};
                return {start, i + 1, i + 1, i + 1 >= len};
            }
            size_t brk = afterSpace > start ? afterSpace : i;
            return {start, brk, brk, false};
        }
        bool space = d[i] == ' ' || d[i] == '\t';
        utf8::next(d, len, i);
        if (space) afterSpace = i;
    }
}

inline size_t paragraphStart(const char *d, size_t pos) {
    while (pos > 0 && d[pos - 1] != '\n') pos--;
    return pos;
}

// The visual line that shows byte `pos`.
inline Line lineOf(const char *d, size_t len, size_t pos, int cols) {
    Line l = wrapLine(d, len, paragraphStart(d, pos), cols);
    while (!l.last && pos >= l.next) l = wrapLine(d, len, l.next, cols);
    return l;
}

// Start of the line above the one that begins at `start` (0 when there is none).
inline size_t previousLine(const char *d, size_t len, size_t start, int cols) {
    return start == 0 ? 0 : lineOf(d, len, start - 1, cols).start;
}

} // namespace layout

class TextBuffer {
public:
    explicit TextBuffer(size_t limit) : _limit(limit) {}
    ~TextBuffer() { free(_d); }
    TextBuffer(const TextBuffer &) = delete;
    TextBuffer &operator=(const TextBuffer &) = delete;

    const char *data() const { return _d ? _d : ""; }
    size_t size() const { return _len; }
    size_t limit() const { return _limit; }
    size_t cursor = 0;

    bool reserve(size_t n) {
        if (n > _limit) return false;
        if (n + 1 <= _cap) return true;
        size_t cap = n + 1 + 1024;
        if (cap > _limit + 1) cap = _limit + 1;
        char *p = (char *)realloc(_d, cap);
        if (!p) return false;
        _d = p;
        _cap = cap;
        _d[_len] = 0;
        return true;
    }
    char *raw() { return _d; }
    // After writing up to reserve()d bytes straight into raw(): drops '\r' and zero bytes.
    void setLoaded(size_t n) {
        _len = 0;
        for (size_t i = 0; i < n; i++)
            if (_d[i] != '\r' && _d[i] != 0) _d[_len++] = _d[i];
        if (_d) _d[_len] = 0;
        cursor = 0;
    }

    bool insert(const char *s, size_t n) {
        if (!reserve(_len + n)) return false;
        memmove(_d + cursor + n, _d + cursor, _len - cursor + 1);
        memcpy(_d + cursor, s, n);
        _len += n;
        cursor += n;
        return true;
    }
    size_t before(size_t pos) const {
        if (!pos) return 0;
        do pos--;
        while (pos > 0 && utf8::isContinuation(_d[pos]));
        return pos;
    }
    size_t after(size_t pos) const {
        if (pos < _len) utf8::next(_d, _len, pos);
        return pos;
    }
    void erase(size_t from, size_t to) {
        if (from >= to || to > _len) return;
        memmove(_d + from, _d + to, _len - to + 1);
        _len -= to - from;
        cursor = from;
    }
    bool backspace() {
        if (!cursor) return false;
        erase(before(cursor), cursor);
        return true;
    }
    bool del() {
        if (cursor >= _len) return false;
        erase(cursor, after(cursor));
        return true;
    }

private:
    char *_d = nullptr;
    size_t _len = 0, _cap = 0, _limit;
};
