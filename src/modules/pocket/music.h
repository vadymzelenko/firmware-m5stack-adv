#pragma once
// Music that keeps playing whatever is on the screen. The player screen, the desktop and the global
// media keys only talk to this service.
#include "audio_engine.h"
#include "logic/play_queue.h"
#include "playlist.h"
#include <string>

namespace music {

struct Now {
    audio::Status audio{audio::State::Idle, 0, 0, 0};
    PlayMode mode = PlayMode::Order;
    uint32_t index = 0, count = 0;
    int volume = 0;
    uint32_t changes = 0; // grows with every new track, mode or volume
    bool broken = false;  // gave up after too many damaged files
};

enum class Start : uint8_t { Ok, NoTracks, CannotRead, Cancelled, NoMemory };

bool active(); // the decoder is loaded (playing or paused)
// Loads the library and the decoder and continues the last track, paused. With a path (relative to
// /music) that track starts at once.
Start start(const std::string &path, const Playlist::Progress &progress);
void stop(); // saves the position and frees all memory

// For apps that need the memory or the sound output: the music leaves completely, and resume() lets it go
// on at the same place. Every call is harmless when there is nothing to do.
void suspend();
void yieldFor(uint32_t bytes, uint32_t block); // suspends only when this much memory is not free
bool suspended();
bool resume(); // true when the player is loaded again; false while the memory is still taken
Start rescan(const Playlist::Progress &progress);

Now now();
std::string path(); // current track, relative; empty when nothing is loaded
std::string pathOf(uint32_t index);
int32_t find(const std::string &text, uint32_t from);

enum class Request : uint8_t { None, Toggle, Next, Previous, Louder, Quieter };
void request(Request r); // done by the music task within 25 ms, may be called from any task
void toggle();
int storedVolume(); // also works while nothing is loaded
void storeVolume(int volume);
void skip(bool forward);
void seekBy(int32_t ms);
void changeVolume(int by);
void cycleMode();
void select(uint32_t index);
void save();
void ignoreButton(); // the side button is still down from starting the player

// Everything that must go on in the background: next track, side button, saving. Runs in its own task
// on the device; the tests call it between keys.
void service();

} // namespace music
