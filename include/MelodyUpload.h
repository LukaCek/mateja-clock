#pragma once
#include "AlarmMelodyAssets.h"

// Owned by one existing authenticated phone setup session. No file or
// SD lease survives a request; preemption leaves only an ignored .part file.
class MelodyUpload {
 public:
  bool begin(uint8_t slot, uint32_t bytes, uint32_t checksum, bool requireCrc=true);
  bool appendRaw(uint32_t offset,const uint8_t* data,size_t n);
  bool append(uint32_t offset, const char* hex);
  bool finish();
  void cancel() { slot_=0; }
  bool active() const { return slot_!=0; }
  uint32_t offset() const { return offset_; }
 private:
  uint8_t slot_=0;
  bool requireCrc_=true;
  uint32_t bytes_=0, offset_=0, expected_=0, crc_=0xffffffffu;
  uint64_t energy_=0, firstEnergy_=0;
  uint32_t samples_=0, firstSamples_=0;
  int64_t sum_=0;
  bool levels(const uint8_t* data,size_t n,uint32_t offset);
};
namespace alarmmelody {
bool validFile(uint8_t slot); // caller owns SD arbiter
uint16_t available(); // nonblocking SD lease, bit 0 always present (legacy fallback)
}
