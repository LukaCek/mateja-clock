#include "RtcLinkService.h"

#include "hardware_pins.h"
#include "DiagnosticLog.h"
#include <esp_timer.h>
#include <esp_system.h>

namespace {
std::int64_t monotonicMs() { return esp_timer_get_time() / 1000; }
}

void RtcLinkService::begin(HardwareSerial& link) {
  link_ = &link;
  link_->begin(pins::kRtcUartBaud, SERIAL_8N1, pins::kRtcUartRx,
               pins::kRtcUartTx);
  DIAG_PRINTF("[RTC_LINK] link=%s baud=%lu proto=%u\n",
                &link == &Serial ? "Serial (USB)" : "dedicated UART",
                static_cast<unsigned long>(pins::kRtcUartBaud),
                static_cast<unsigned>(rtclink::kProtocolVersion));
}

void RtcLinkService::update() {
  if (link_ == nullptr) {
    return;
  }
  const std::int64_t nowMs = monotonicMs();
  while (link_->available() > 0) {
    core_.pushByte(static_cast<std::uint8_t>(link_->read()), nowMs);
  }
  core_.onTick(nowMs);
  const bool normal=core_.hasOutFrame();
  if (normal) {link_->write(core_.outData(), core_.outLength());core_.clearOutFrame();}
  auto& q=diaglog::queue();
  if(!core_.diagnosticActive(nowMs)){q.disable();return;}
  if(!q.enabled()){
    if(!q.enable())return;
    diaglog::mirrorFormatted("[CYD_DIAG] version=%s uptime_ms=%lu heap=%u reset_reason=%u\n",MATEJA_CLOCK_VERSION,(unsigned long)nowMs,ESP.getFreeHeap(),unsigned(esp_reset_reason()));diagnosticLastStatusAt_=uint32_t(nowMs);
  }
  // RTC/inputs always win. Reserve one full normal frame even after queuing
  // the largest diagnostic chunk; no flush or blocking wait for diagnostics.
  if(normal||uint32_t(nowMs)-diagnosticLastAt_<rtcdiag::kSendIntervalMs||link_->availableForWrite()<2*rtclink::kMaxFrame)return;
  if(uint32_t(nowMs)-diagnosticLastStatusAt_>=5000){
    diagnosticLastStatusAt_=uint32_t(nowMs);
    char status[rtcdiag::kMaxLine+1];const int n=snprintf(status,sizeof(status),"[CYD_DIAG] uptime_ms=%lu heap=%u largest=%u rtc=%u battery_valid=%u cell_mV=%u wifi=%u sd=%u alarm=%u power=%u pwm=%u drops=%lu reset_reason=%u\n",(unsigned long)nowMs,ESP.getFreeHeap(),ESP.getMaxAllocHeap(),unsigned(rtcValid()),unsigned(batteryKnown()),unsigned(batteryMv()),unsigned(diagnosticWifi_),unsigned(diagnosticSd_),unsigned(diagnosticAlarm_),unsigned(diagnosticPower_),unsigned(diagnosticBrightness_),(unsigned long)q.drops(),unsigned(esp_reset_reason()));
    if(n>0&&size_t(n)<sizeof(status))q.push(status,uint16_t(n),false);
  }
  uint8_t data[rtclink::kMaxFrame];uint32_t sequence=0;const uint8_t n=q.next(data,sizeof(data),sequence);if(!n)return;
  if(link_->write(data,n)!=n)q.failed(sequence);
  diagnosticLastAt_=uint32_t(nowMs);
}

bool RtcLinkService::connected() const {
  return core_.connected(monotonicMs());
}

bool RtcLinkService::protocolCompatible() const {
  return core_.protocolCompatible();
}

std::int64_t RtcLinkService::lastSeenMs() const {
  return core_.lastSeenMs();
}

bool RtcLinkService::rtcValid() const { return core_.rtcFresh(monotonicMs()); }
std::uint32_t RtcLinkService::rtcEpoch() const { return core_.rtcEpoch(); }
std::int64_t RtcLinkService::estimatedRtcEpoch() const {
  return core_.estimatedRtcEpoch(monotonicMs());
}
bool RtcLinkService::alarmSwitchKnown() const { return core_.alarmSwitchKnown(); }
bool RtcLinkService::alarmSwitchOn() const { return core_.alarmSwitchOn(); }
std::uint32_t RtcLinkService::switchObservationSequence() const {
  return core_.switchObservationSequence();
}
std::int64_t RtcLinkService::switchObservationAtMs() const {
  return core_.switchObservationAtMs();
}
bool RtcLinkService::lastSwitchObservationFromStatus() const {
  return core_.lastSwitchObservationFromStatus();
}
bool RtcLinkService::volumeKnown() const { return core_.volumeKnown(); }
std::uint8_t RtcLinkService::volumePercent() const {
  return core_.volumePercent();
}

std::uint32_t RtcLinkService::consumeSnoozePressed() {
  return core_.consumeSnoozePressed();
}

void RtcLinkService::synchronize(std::int64_t trustedEpoch) {
  core_.synchronize(trustedEpoch, monotonicMs());
}

bool RtcLinkService::forceSync(std::int64_t trustedEpoch) {
  return core_.forceSync(trustedEpoch, monotonicMs());
}

void RtcLinkService::requestStatus() {
  core_.requestStatusNow(monotonicMs());
}

bool RtcLinkService::batteryKnown() const {
  return core_.batteryKnown(monotonicMs());
}

std::uint16_t RtcLinkService::batteryMv() const {
  return batteryKnown() ? core_.batteryMv() : 0;
}

void RtcLinkService::printStatus() const {
  DIAG_PRINTF(
      "[RTC_LINK] connected=%s compat=%s rtc=%s epoch=%u switch=%s volume=%s "
      "frames=%u accepted=%u rejected=%u crc=%u u=%u/l=%u/v=%u "
      "ping=%u status=%u writes=%u results=%u last_seen_ms=%lld\n",
      connected() ? "yes" : "no",
      core_.protocolCompatible() ? "yes" : "no",
      rtcValid() ? "yes" : "no",
      static_cast<unsigned>(core_.rtcEpoch()),
      core_.alarmSwitchKnown() ? (core_.alarmSwitchOn() ? "on" : "off")
                               : "none",
      core_.volumeKnown() ? "yes" : "no",
      static_cast<unsigned>(core_.framesValid()),
      static_cast<unsigned>(core_.framesAccepted()),
      static_cast<unsigned>(core_.framesRejected()),
      static_cast<unsigned>(core_.crcErrors()),
      static_cast<unsigned>(core_.unknownTypes()),
      static_cast<unsigned>(core_.tooLongFrames()),
      static_cast<unsigned>(core_.versionMismatches()),
      static_cast<unsigned>(core_.pingsSent()),
      static_cast<unsigned>(core_.statusesSent()),
      static_cast<unsigned>(core_.rtcWritesSent()),
      static_cast<unsigned>(core_.setRtcResultsSeen()),
      static_cast<long long>(core_.lastSeenMs()));
  DIAG_PRINTF("[RTC_SYNC] state=%s result=%d failures=%u sample_age_ms=%lld retry_due_ms=%lld\n",
                RtcLinkCore::syncStateName(core_.syncState()), core_.lastSetRtcResult(),
                static_cast<unsigned>(core_.syncFailures()),
                static_cast<long long>(core_.rtcAgeMs(monotonicMs())),
                static_cast<long long>(core_.nextSyncAtMs()));
  DIAG_PRINTF("[BATTERY] valid=%u cell_mV=%u\n", batteryKnown() ? 1U : 0U,
                static_cast<unsigned>(batteryMv()));
}
