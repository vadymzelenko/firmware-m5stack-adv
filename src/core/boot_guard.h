#pragma once

// Keeps a bad SD card, setting or peripheral from making the device look dead.
// Remembers across resets how far setup() got; after a crash the reason is shown on the
// screen and the next start leaves out the optional parts.
namespace bootguard {
void begin();                  // first thing in setup()
void stage(const char *name);  // what setup() is about to do (string literal, max 15 chars)
void report();                 // after tft.init(): shows the last crash, if there was one
void ready();                  // everything that can hang without the user is behind us
void done();                   // setup() finished
int failures();                // failed starts in a row: 0 = normal, 1 = careful, 2+ = minimal
} // namespace bootguard
