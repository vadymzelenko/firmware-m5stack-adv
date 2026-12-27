#pragma once
#include <string>

// File manager for the SD card and the internal memory.
void fileManager();
// Notes: plain text files in /notes on the card (internal memory without a card).
void notesApp();
std::string notesFolder(); // creates the folder when needed

// Bruce specific actions for a file (send IR, run script, show picture...). Implemented by the firmware.
void bruceFileActions(const std::string &path);
