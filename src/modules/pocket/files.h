#pragma once
#include <string>

// Each of these is a window: left with Alt + Tab it continues where it was, the close functions forget that.

// File manager for the SD card and the internal memory.
void fileManager();
void closeFileManager();
// Notes: plain text files in /notes on the card (internal memory without a card).
void notesApp();
void closeNotes();
std::string notesFolder(); // creates the folder when needed
// Code: JavaScript files in /scripts.
void codeApp();
void closeCode();

// Bruce specific actions for a file (send IR, run script, show picture...). Implemented by the firmware.
void bruceFileActions(const std::string &path);
