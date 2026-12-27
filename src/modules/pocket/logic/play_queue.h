#pragma once
// Decides which track comes next. Only a few integers of state, whatever the library size.
#include "shuffle.h"

enum class PlayMode : uint8_t { Order, Shuffle, RepeatOne };

class PlayQueue {
public:
    struct State { // everything needed to continue after a reboot
        uint32_t count = 0, track = 0, seed = 0, start = 0, played = 0;
        PlayMode mode = PlayMode::Order;
    };

    void begin(uint32_t count, uint32_t seed) {
        _s = State();
        _s.count = count;
        _s.seed = seed;
        _order.reset(count, seed);
    }
    // False when the state does not fit this library.
    bool restore(const State &s, uint32_t count) {
        if (s.count != count || s.track >= count || s.start >= count || s.played >= count) return false;
        if (s.mode > PlayMode::RepeatOne) return false;
        _s = s;
        _order.reset(count, s.seed);
        return true;
    }
    const State &state() const { return _s; }
    uint32_t track() const { return _s.track; }
    PlayMode mode() const { return _s.mode; }

    void setMode(PlayMode m, uint32_t seed) {
        _s.mode = m;
        if (m == PlayMode::Shuffle) startShuffle(seed);
    }
    void select(uint32_t track, uint32_t seed) {
        if (track >= _s.count) return;
        _s.track = track;
        if (_s.mode == PlayMode::Shuffle) startShuffle(seed); // a new session starts at the chosen track
    }
    // The track has ended by itself.
    void advance(uint32_t seed) {
        if (_s.mode != PlayMode::RepeatOne) next(seed);
    }
    // The user (or a broken file) asks for another track.
    void next(uint32_t seed) {
        if (!_s.count) return;
        if (_s.mode != PlayMode::Shuffle) {
            _s.track = (_s.track + 1) % _s.count;
        } else if (_s.played + 1 < _s.count) {
            _s.played++;
            _s.track = _order.at((_s.start + _s.played) % _s.count);
        } else { // every track was played once: new round that does not begin with the current track
            startShuffle(seed);
            if (_s.count > 1) {
                _s.start = (_s.start + 1) % _s.count;
                _s.track = _order.at(_s.start);
            }
        }
    }
    void previous() {
        if (!_s.count) return;
        if (_s.mode != PlayMode::Shuffle) {
            _s.track = (_s.track + _s.count - 1) % _s.count;
        } else if (_s.played) {
            _s.played--;
            _s.track = _order.at((_s.start + _s.played) % _s.count);
        }
    }

private:
    void startShuffle(uint32_t seed) {
        _s.seed = seed;
        _order.reset(_s.count, seed);
        _s.start = _order.positionOf(_s.track);
        _s.played = 0;
    }
    State _s;
    ShuffleOrder _order;
};
