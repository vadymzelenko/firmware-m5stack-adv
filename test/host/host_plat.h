#pragma once
// Arduino bits the pocket apps use, with a virtual clock so tests run instantly.
#include <cstdint>
#include <cstring>
uint32_t millis();
void delay(uint32_t ms);
