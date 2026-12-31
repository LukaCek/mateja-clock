#pragma once
#include <cstdint>
#include "HomeLogic.h"

namespace powersaver {
enum class Mode : uint8_t { Normal, Moderate, Critical };
constexpr uint32_t kIdleMs=300000, kWindowMs=60000, kTrendHoldMs=600000,
                   kNtfyPeriodMs=3600000, kNtfyWindowMs=180000;

// Only the C3's valid, distinct voltage observations drive this estimate.
// This is explicitly not charge-current sensing; a stable plateau alone
// cannot establish that the charger is connected.
class Policy {
 public:
  void activity(uint32_t now){lastActivity_=now;}
  bool idle(uint32_t now)const{return now-lastActivity_>=kIdleMs;}
  void resetMeasurement(uint32_t now){valid_=false;charging_=false;seenSample_=false;filtered_=0;resetTrend(now);setMode(Mode::Normal,now);}
  void observe(uint32_t now,bool valid,uint16_t mv,uint32_t sampleId,uint16_t load){
    if(!loadKnown_||load!=load_){loadKnown_=true;load_=load;resetTrend(now);}
    if(!valid||home::batteryPercentFromMv(mv)<0){if(valid_||seenSample_)resetMeasurement(now);return;}
    if(charging_&&now-lastRiseAt_>=kTrendHoldMs)charging_=false;
    if(seenSample_&&sampleId==lastSample_) {
      if(valid_&&now-lastSampleNow_>=15000){valid_=false;charging_=false;filtered_=0;resetTrend(now);setMode(Mode::Normal,now);}
      else updateMode(now);
      return;
    }
    if(seenSample_&&now-lastSampleNow_>15000)resetMeasurement(now);
    seenSample_=valid_=true;lastSample_=sampleId;lastSampleNow_=now;
    // Fixed-point EWMA; roughly a minute of samples, no repeated polling of
    // the same frame and no zero-voltage samples on a disconnected link.
    if(!filtered_)filtered_=uint32_t(mv)*16U;
    else filtered_=(filtered_*11U+uint32_t(mv)*16U+6U)/12U;
    if(now-trendResetAt_>=kWindowMs){
      if(!windowCount_)windowStarted_=now;
      windowSum_+=mv;++windowCount_;
      if(now-windowStarted_>=kWindowMs-5000){
        if(windowCount_>=9){const uint16_t mean=uint16_t(windowSum_/windowCount_);appendWindow(mean,now);}
        else resetTrend(now);
        windowSum_=0;windowCount_=0;
      }
    }
    updateMode(now);
  }
  Mode mode()const{return mode_;}
  bool valid()const{return valid_;}
  bool likelyCharging()const{return valid_&&charging_;}
  int percent()const{return valid_?home::batteryPercentFromMv(uint16_t((filtered_+8)/16)):-1;}
  unsigned brightnessPercent(uint32_t now,bool protectedUi)const{
    if(protectedUi||mode_==Mode::Normal)return 100;
    if(mode_==Mode::Critical)return 50;
    return now-lastActivity_<kIdleMs?100:50;
  }
  bool blankHome(uint32_t now,bool homeIdle)const{return homeIdle&&mode_==Mode::Critical&&now-lastActivity_>=kIdleMs;}
  uint32_t optionalInterval(uint32_t normal)const{return mode_==Mode::Normal?normal:mode_==Mode::Moderate?900000U:3600000U;}
  bool backgroundMayStart(uint32_t now)const{
    if(mode_==Mode::Normal)return true;
    const uint32_t period=mode_==Mode::Moderate?900000U:3600000U;
    return now-modeAt_>=period&&(!backgroundSeen_||now-lastBackground_>=period);
  }
  void backgroundStarted(uint32_t now){backgroundSeen_=true;lastBackground_=now;}
  // Count only eligible connected receive time; safety preemption pauses the
  // window without wasting its remaining time. No checkpoint manipulation.
  bool ntfyAllowed(uint32_t now,bool eligible){
    if(mode_!=Mode::Critical){windowOpen_=false;windowElapsed_=0;windowEligible_=false;return true;}
    if(windowOpen_&&windowEligible_)windowElapsed_+=now-windowAt_;
    windowAt_=now;windowEligible_=false;
    if(windowOpen_&&windowElapsed_>=kNtfyWindowMs){windowOpen_=false;windowElapsed_=0;}
    if(!windowOpen_&&now-ntfyLast_>=kNtfyPeriodMs&&eligible){windowOpen_=true;windowElapsed_=0;ntfyLast_=now;}
    windowEligible_=windowOpen_&&eligible;
    return windowEligible_;
  }
  bool ntfyWindowOpen()const{return windowOpen_;}
 private:
  void setMode(Mode next,uint32_t now){if(next==mode_)return;mode_=next;modeAt_=now;if(next==Mode::Critical){ntfyLast_=now;windowOpen_=false;windowElapsed_=0;windowEligible_=false;}else{windowOpen_=false;windowElapsed_=0;windowEligible_=false;}}
  void updateMode(uint32_t now){
    const int p=percent();if(!valid_||charging_){setMode(Mode::Normal,now);return;}
    // Enter at approved thresholds; exits have 3 percentage-point hysteresis.
    if(mode_==Mode::Critical&&p<28)return;
    if(p<25){setMode(Mode::Critical,now);return;}
    if(mode_!=Mode::Normal&&p<83){setMode(Mode::Moderate,now);return;}
    setMode(p<=80?Mode::Moderate:Mode::Normal,now);
  }
  void resetTrend(uint32_t now){trendResetAt_=now;windowCount_=windowSum_=0;meanCount_=0;}
  void appendWindow(uint16_t mean,uint32_t now){
    if(meanCount_&&int(mean)-int(means_[meanCount_-1])>25){meanCount_=0;} // one rebound/step is not a five-minute trend
    if(meanCount_==6){for(unsigned i=1;i<6;++i)means_[i-1]=means_[i];--meanCount_;}
    means_[meanCount_++]=mean;
    if(meanCount_>=3&&int(mean)-int(means_[meanCount_-3])<=-25)charging_=false;
    if(meanCount_<6)return;
    unsigned rises=0;bool smooth=true;
    for(unsigned i=1;i<6;++i){const int delta=int(means_[i])-int(means_[i-1]);if(delta>0)++rises;if(delta<-8||delta>25)smooth=false;}
    if(smooth&&rises>=4&&int(means_[5])-int(means_[0])>=40){charging_=true;lastRiseAt_=now;}
  }
  Mode mode_=Mode::Normal;
  bool valid_=false,charging_=false,seenSample_=false,loadKnown_=false,backgroundSeen_=false;
  bool windowOpen_=false,windowEligible_=false;
  uint16_t load_=0,means_[6]{};unsigned meanCount_=0,windowCount_=0;uint32_t windowSum_=0;
  uint32_t filtered_=0,lastSample_=0,lastSampleNow_=0,lastRiseAt_=0,trendResetAt_=0,windowStarted_=0,lastActivity_=0,modeAt_=0,lastBackground_=0,ntfyLast_=0,windowAt_=0,windowElapsed_=0;
};
}
