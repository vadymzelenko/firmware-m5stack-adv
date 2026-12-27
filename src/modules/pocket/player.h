#pragma once
#include <string>

// Full screen MP3 player for /music on the SD card. `startWith`: optional track to begin with,
// as a path relative to the music folder.
void musicPlayer(const std::string &startWith = "");
