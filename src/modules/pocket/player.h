#pragma once
#include <string>

// Full screen MP3 player for /music on the SD card. `startWith`: optional track to begin with,
// as a path relative to the music folder.
void musicPlayer(const std::string &startWith = "");

// Pocket mode: seconds without a key until the screen turns off, 0 = only by hand.
int playerLockSeconds();
void setPlayerLockSeconds(int seconds);
