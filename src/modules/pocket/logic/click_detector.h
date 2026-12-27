#pragma once
// Turns one physical button into three commands: click, double click, hold.
#include <cstdint>

enum class Click : uint8_t { None, Single, Double, Hold };

class ClickDetector {
public:
    static constexpr uint32_t DEBOUNCE_MS = 25;
    static constexpr uint32_t DOUBLE_GAP_MS = 350; // wait this long for a second click
    static constexpr uint32_t HOLD_MS = 1000;

    // Call often (every ~10-20 ms) with the current level.
    Click update(bool down, uint32_t now) {
        if (down != _raw) {
            _raw = down;
            _rawSince = now;
        }
        if (_raw != _stable && now - _rawSince >= DEBOUNCE_MS) {
            _stable = _raw;
            if (_stable) {
                _pressedAt = now;
                _held = false;
            } else if (!_held) {
                if (_clicks == 1) {
                    _clicks = 0;
                    return Click::Double;
                }
                _clicks = 1;
                _releasedAt = now;
            }
        }
        if (_stable && !_held && now - _pressedAt >= HOLD_MS) {
            _held = true;
            _clicks = 0;
            return Click::Hold;
        }
        if (!_stable && !_raw && _clicks == 1 && now - _releasedAt >= DOUBLE_GAP_MS) {
            _clicks = 0;
            return Click::Single;
        }
        return Click::None;
    }
    // Forget the current press (used when the player opens with the button still down).
    void ignoreCurrentPress() {
        _held = true;
        _clicks = 0;
    }

private:
    bool _raw = false, _stable = false, _held = false;
    uint8_t _clicks = 0;
    uint32_t _rawSince = 0, _pressedAt = 0, _releasedAt = 0;
};
