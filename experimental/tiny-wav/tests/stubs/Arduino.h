#pragma once
#include <cstddef>
#include <cstdint>
constexpr int OUTPUT = 1, LOW = 0;
uint32_t micros();
uint32_t millis();
void dacDisable(uint8_t);
void pinMode(uint8_t, int);
void digitalWrite(uint8_t, int);
