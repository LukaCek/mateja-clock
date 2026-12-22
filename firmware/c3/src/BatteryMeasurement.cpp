#include "BatteryMeasurement.h"
namespace battery {
Reading evaluate(const uint16_t (&samples)[kSampleCount]) {
  uint16_t sorted[kSampleCount];
  for (uint8_t i=0; i<kSampleCount; ++i) {
    sorted[i]=samples[i];
    for (uint8_t j=i; j>0 && sorted[j]<sorted[j-1]; --j) {
      const auto tmp=sorted[j]; sorted[j]=sorted[j-1]; sorted[j-1]=tmp;
    }
  }
  const uint16_t adc=sorted[kSampleCount/2];
  // Round using 64-bit multiplication; 31.71k / 9.96k = 3.18373494.
  const uint32_t mv=(uint64_t(adc)*(kUpperOhms+kLowerOhms)+kLowerOhms/2)/kLowerOhms;
  const bool valid=adc<=2500 && mv>=2500 && mv<=4300;
  return {adc, static_cast<uint16_t>(mv>65535 ? 65535 : mv), valid};
}
}
