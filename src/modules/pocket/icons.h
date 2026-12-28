#pragma once
// Outlined icons. Each one is a list of strokes on a 24 x 24 grid, drawn with anti-aliasing at any size.
#include <cstdint>

namespace gfx {

enum class Icon : uint8_t {
    None, Music, Folder, Note, Phone, Wifi, Bluetooth, Antenna, Radio, Remote, Play, Pause, Clock, Tools,
    Wires, Gear, Code, File, Text, Plus, Card, Battery, Windows, Chip, Next, Check, Alert, Terminal, COUNT
};

// stroke is the line width in pixels x 10, 0 picks one that suits the size.
void icon(int x, int y, int size, Icon which, uint16_t fg, uint16_t bg, int stroke = 0);

} // namespace gfx
