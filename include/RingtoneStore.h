#pragma once
#include "RingtoneCatalog.h"
namespace ringtone {
// Main loop only, after storage and SD initialization.
void begin(bool mounted);
const Catalog& local();
const char* selectedHash(); // empty = original
const char* selectedName();
const char* activePath();
bool available();
bool select(const char* hash); // empty = original
bool publish(unsigned slot, const Entry& entry); // after verified download
// Worker operations: no lock held across networking or a delay.
bool prepare(unsigned slot);
bool append(unsigned slot, uint32_t offset, const uint8_t* data, size_t bytes);
bool readStage(unsigned slot, uint32_t offset, uint8_t* data, size_t bytes);
bool finish(unsigned slot, uint32_t bytes);
}
