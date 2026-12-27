#pragma once
// Random order without repeats and without a table in RAM: a keyed permutation of [0, n)
// (balanced Feistel network + cycle walking). at(p) gives the track played at position p,
// positionOf() is its inverse, so "previous" and "start from this track" work too.
#include <cstdint>

class ShuffleOrder {
public:
    void reset(uint32_t count, uint32_t seed) {
        _n = count;
        _seed = seed;
        _half = 1;
        while ((1ull << (2 * _half)) < _n) _half++;
        _mask = (1u << _half) - 1;
    }
    uint32_t count() const { return _n; }
    uint32_t seed() const { return _seed; }

    uint32_t at(uint32_t pos) const {
        if (_n < 2) return 0;
        do pos = forward(pos);
        while (pos >= _n);
        return pos;
    }
    uint32_t positionOf(uint32_t item) const {
        if (_n < 2) return 0;
        do item = backward(item);
        while (item >= _n);
        return item;
    }

private:
    static constexpr int ROUNDS = 6;
    uint32_t round(uint32_t r, uint32_t v) const {
        uint32_t x = v * 0x9E3779B1u ^ (_seed + r * 0x85EBCA6Bu);
        x ^= x >> 15;
        x *= 0xC2B2AE35u;
        x ^= x >> 13;
        x *= 0x27D4EB2Fu;
        x ^= x >> 16;
        return x & _mask;
    }
    uint32_t forward(uint32_t v) const {
        uint32_t l = v >> _half, r = v & _mask;
        for (int i = 0; i < ROUNDS; i++) {
            uint32_t t = l ^ round(i, r);
            l = r;
            r = t;
        }
        return (l << _half) | r;
    }
    uint32_t backward(uint32_t v) const {
        uint32_t l = v >> _half, r = v & _mask;
        for (int i = ROUNDS - 1; i >= 0; i--) {
            uint32_t t = r ^ round(i, l);
            r = l;
            l = t;
        }
        return (l << _half) | r;
    }

    uint32_t _n = 0, _seed = 0, _mask = 1;
    int _half = 1;
};
