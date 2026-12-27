#pragma once
// MP3 decoder running in its own task. The user interface only sends commands and reads the status.
#include <cstdint>
#include <string>

namespace audio {

enum class State : uint8_t { Idle, Playing, Paused, Ended, Failed };

struct Status {
    State state;
    uint32_t positionMs;
    uint32_t durationMs;
    uint16_t bitrateKbps;
};

constexpr int VOLUME_STEPS = 20;

bool begin(); // allocates the decoder, the DMA buffers and the task
void end();   // stops and frees everything

void play(const std::string &path, uint32_t fromMs, bool paused = false);
void pause(bool paused);
void seek(uint32_t ms);
void setVolume(int step); // 0..VOLUME_STEPS
Status status();

} // namespace audio
