#pragma once
// UTF-8 helpers shared by the text renderer, the editor and the playlist sorter.
// Platform independent: covered by test/host.
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace utf8 {

// Decodes the code point at s[i] and advances i. Malformed bytes are returned as U+FFFD, one byte at a time.
inline uint32_t next(const char *s, size_t n, size_t &i) {
    uint8_t c = (uint8_t)s[i++];
    if (c < 0x80) return c;
    int extra = (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : 0;
    if (!extra || i + extra > n) return 0xFFFD;
    uint32_t cp = c & (0x3F >> extra);
    for (int k = 0; k < extra; k++) {
        uint8_t d = (uint8_t)s[i + k];
        if ((d & 0xC0) != 0x80) return 0xFFFD;
        cp = (cp << 6) | (d & 0x3F);
    }
    i += extra;
    return cp;
}

// Writes cp to out (at least 4 bytes), returns the number of bytes used.
inline size_t encode(uint32_t cp, char *out) {
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

inline bool isContinuation(char c) { return ((uint8_t)c & 0xC0) == 0x80; }

inline size_t length(const char *s, size_t n) {
    size_t i = 0, cols = 0;
    while (i < n) {
        next(s, n, i);
        cols++;
    }
    return cols;
}
inline size_t length(const char *s) { return length(s, strlen(s)); }

// Byte offset of the given column (clamped to n).
inline size_t offsetOf(const char *s, size_t n, size_t col) {
    size_t i = 0;
    while (i < n && col--) next(s, n, i);
    return i;
}

// Lower case for Latin and Cyrillic (Russian, Ukrainian), enough for sorting names.
inline uint32_t lower(uint32_t cp) {
    if (cp >= 'A' && cp <= 'Z') return cp + 32;
    if (cp >= 0x410 && cp <= 0x42F) return cp + 32;
    if (cp >= 0x400 && cp <= 0x40F) return cp + 80;
    if (cp == 0x490) return 0x491;
    return cp;
}

// Case insensitive comparison where digit runs compare by value ("2" < "10").
// '/' sorts first so the files of a folder stay together.
inline int naturalCompare(const char *a, const char *b) {
    size_t na = strlen(a), nb = strlen(b), i = 0, j = 0;
    while (i < na && j < nb) {
        if (a[i] >= '0' && a[i] <= '9' && b[j] >= '0' && b[j] <= '9') {
            while (i < na && a[i] == '0') i++;
            while (j < nb && b[j] == '0') j++;
            size_t si = i, sj = j;
            while (i < na && a[i] >= '0' && a[i] <= '9') i++;
            while (j < nb && b[j] >= '0' && b[j] <= '9') j++;
            if (i - si != j - sj) return (i - si) < (j - sj) ? -1 : 1;
            int c = memcmp(a + si, b + sj, i - si);
            if (c) return c;
            continue;
        }
        uint32_t ca = lower(next(a, na, i)), cb = lower(next(b, nb, j));
        if (ca == cb) continue;
        if (ca == '/') return -1;
        if (cb == '/') return 1;
        return ca < cb ? -1 : 1;
    }
    if (i < na) return 1;
    if (j < nb) return -1;
    return strcmp(a, b); // stable order for names that only differ in case or leading zeros
}

} // namespace utf8
