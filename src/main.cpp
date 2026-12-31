#include <Adafruit_GFX.h>
#include "DiagnosticLog.h"
#include <Adafruit_ST7789.h>
#include <Arduino.h>
#include <SD.h>
#include <SPI.h>
#include <U8g2_for_Adafruit_GFX.h>
#if defined(MATEJA_GRACE_DIAGNOSTIC)
#include <esp_ota_ops.h>
#endif

#include <cerrno>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <new>
#include <memory>

#include "AlarmAudit.h"
#if defined(MATEJA_BETA_REVISION) && (!defined(MATEJA_TINY_PCM_WAV) || \
    defined(MATEJA_WORKER_DIAGNOSTIC_MODE) || defined(MATEJA_GRACE_DIAGNOSTIC) || \
    defined(MATEJA_RTC_SCHEDULE_DIAGNOSTIC) || defined(MATEJA_NTFY_OWNER_DIAGNOSTIC) || \
    defined(MATEJA_NTFY_ARCH_BENCHMARK))
#error Beta must use normal Tiny firmware
#endif
#include "AlarmAudio.h"
#include "AlarmLogic.h"
#include "AlarmScreens.h"
#include "LocalSettingsScreens.h"
#include "SoundSettingsScreen.h"
#include "AlarmService.h"
#include "AlarmSwitchGuard.h"
#include "AnniversaryLogic.h"
#include "AnniversaryState.h"
#include "SetupPortal.h"
#include "LocalMemoryStore.h"
#include "PortalServices.h"
#include "BrightnessService.h"
#include "BatterySaver.h"
#include "AnniversaryPreview.h"
#include "StorageStats.h"
#include "DeviceStore.h"
#include "EmojiService.h"
#include "FullReset.h"
#include "HomeScreen.h"
#include "HomeLogic.h"
#include "ClockUi.h"
#include "ImmichSyncService.h"
#include "MessageScreens.h"
#include "MessageService.h"
#include "NtfyClient.h"
#include "NtfyBenchmark.h"
#include "NtfyConfig.h"
#include "OtaService.h"
#include "AutoOtaPolicy.h"
#include "OtaTransferScreen.h"
#include <esp_system.h>
#include "PhotoService.h"
#include "RtcLinkService.h"
#include "SdArbiter.h"
#include "StatusProviders.h"
#include "TimeService.h"
#include "TouchTapLogic.h"
#include "WavUploader.h"
#include "WifiConfig.h"
#include "hardware_pins.h"
#include "ntfy_ca_cert.h"

namespace {

constexpr uint32_t kSerialBaud = 115200;
constexpr uint16_t kFallbackBackground = 0x1082;
constexpr uint16_t kWarmWhite = 0xFF7B;
constexpr uint32_t kMinimumTapMs = 60;
constexpr uint32_t kMaximumTapMs = 800;
constexpr uint32_t kTouchCooldownMs = 250;
constexpr uint32_t kSlideshowIntervalMs = 45000;
// Volume must stay unchanged this long before it is persisted to the SD card.
constexpr uint32_t kVolumeStablePersistMs = 3000;
constexpr uint32_t kResetWorkerTimeoutMs = 2000;

SPIClass displaySpi(HSPI);
SPIClass sdSpi(VSPI);
Adafruit_ST7789 display(&displaySpi, pins::kTftChipSelect,
                        pins::kTftDataCommand, pins::kTftReset);
U8G2_FOR_ADAFRUIT_GFX unicodeText;
PhotoService photos(display, sdSpi);
ImmichSyncService* immichSync = nullptr;
AnniversaryState anniversaryState;
bool anniversaryStateReady = false;
uint32_t anniversaryCompletionSequence = 0;
uint32_t anniversaryNextPollMs = 0;
uint32_t anniversaryNextAttemptMs = 0;
uint16_t anniversaryGalleryIndex = 0;
uint16_t anniversaryProgressIndex = UINT16_MAX;
PhotoProcessingWorker::State anniversaryProgressStage =
    PhotoProcessingWorker::State::kIdle;
TimeService clockTime;
BrightnessService brightness;
powersaver::Policy batterySaver;
#ifdef MATEJA_BATTERY_DIAGNOSTIC
bool batterySimulated=false;
uint16_t batterySimMv=0;
#endif
MessageService messageService;
NtfyClient ntfyClient;
#if defined(MATEJA_WORKER_DIAGNOSTIC_MODE)
bool diagnosticNtfyAuthorized = false;
#endif
OtaService* otaService = nullptr;
AlarmService alarmService;
AlarmAudio alarmAudio;
RtcLinkService rtcLink;
WavUploader wavUploader;
alarmswitch::AlarmSwitchGuard alarmSwitchGuard;
alarmaudit::Record alarmAuditRecord;
bool alarmAuditDirty = false;
uint32_t lastProcessedSwitchSequence = 0;

constexpr char kWavPath[] = "/clock/audio/alarm.wav";
constexpr int kOtaAlarmSafetyMinutes = 15;
uint32_t wavPendingBytes = 0;
char uploadPath[64] = {0};
uint32_t uploadPendingBytes = 0;
bool sdIsMounted = false;
uint32_t brightnessChangedAt;
bool brightnessPending;
enum class PendingReset : uint8_t { None, Gift, Full };
PendingReset pendingReset = PendingReset::None;
uint32_t pendingResetRequestedAtMs = 0;
HomeScreen homeScreen(display, unicodeText, photos, clockTime, messageService,
                      alarmService);
AlarmSettingsScreen alarmSettings(display, unicodeText);
SetupPortal setupPortal;
LocalSettingsScreens localSettingsScreens(display, unicodeText);
SoundSettingsScreen soundSettingsScreen(display,unicodeText);
uint32_t soundSettingsDrawAt=0;
soundpreview::Request soundPreviewRequest;
soundpreview::SelectionGrace soundSelectionGrace;
soundlogic::Choice soundPreviewChoice{};
bool localOtaError = false;
uint32_t localOtaDrawAt = 0;
RingingScreen ringingScreen(display, unicodeText);
MessagePopup messagePopup(display, unicodeText, messageService);
MessagesListScreen messagesListScreen(display, unicodeText, messageService,
                                      clockTime);
MessageDetailScreen messageDetail(display, unicodeText, messageService,
                                  clockTime);
EmojiService emojiService(display);

enum class ScreenMode : uint8_t {
  Home,
  AlarmSettings,
  Ringing,
  MessagesList,
  MessageDetail,
  AnniversaryInvitation,
  AnniversaryGallery,
  AnniversarySync,
  AnniversaryOpening,
  AnniversaryPreviewInvitation,
  AnniversaryPreviewGallery,
  Settings,
  LocalDate,
  LocalOta,
  LocalSound,
  PhoneSetup,
  LocalUpload,
  OtaTransfer,
};
ScreenMode screenMode = ScreenMode::Home;
OtaTransferScreen otaTransferScreen(display,unicodeText);
otatransfer::Progress otaTransferLast{};
uint32_t otaTransferDrawAt=0,otaTransferSummaryAt=0;
bool otaTransferSummary=false;
anniversarypreview::Session anniversaryPreview;

bool browsingMemories() {
  return screenMode == ScreenMode::AnniversaryOpening ||
         screenMode == ScreenMode::AnniversaryGallery || anniversaryPreview.active();
}

bool monthlySyncActive() {
  return immichSync && immichSync->initialAnniversaryActive();
}

// Physical controls on the C3 coprocessor (pot/button/switch over the framed
// UART link). Tracked across loop() so we react to edges rather than levels.
// Volume is applied live on every change and persisted only after it has been
// stable for a while; the switch drives the hardware gate (never the stored
// config), and the button snoozes/dismisses.
uint8_t lastVolume = 0xFF;  // 0xFF == unknown yet
bool volumePersistPending = false;
uint32_t volumeChangedAtMs = 0;
bool volumeOverlayVisible = false;
uint8_t volumeOverlayPercent = 0;
uint32_t volumeOverlayStartMs = 0;
uint32_t volumeOverlayDrawMs = 0;
bool volumeOverlayDirty = false;
bool lastSwitchOn = false;
bool switchKnown = false;


struct QueuedTouchTap {
  uint16_t x;
  uint16_t y;
  uint32_t durationMs;
  uint32_t capturedAtMs;
  uint32_t queuedAtMs;
};
QueueHandle_t touchTapQueue = nullptr;
volatile bool touchIsStable = false;
volatile uint16_t touchDownX = 0;
volatile uint16_t touchDownY = 0;
TaskHandle_t touchTaskHandle = nullptr;
// Since-boot service opportunities, not a substitute for physical tap latency.
// Only the sampler writes these two counters. Main owns all dispatch stats.
std::atomic<uint32_t> samplePeakUs{0}, sampleCount{0};
struct GapStats {
  uint64_t total = 0;
  uint32_t count = 0, peak = 0, over250 = 0;
  void record(uint32_t us) {
    total += us;
    ++count;
    if (us > peak) peak = us;
    if (us > 250000) ++over250;
  }
  void print(const char* label) const {
    if (count) Serial.printf("[UI] %s n=%u mean_us=%u max_us=%u over250=%u\n",
                             label, count, uint32_t(total / count), peak, over250);
  }
};
GapStats dispatchGap, schedulerGap, ringingGap, tlsGap, immichGap, photoGap;
bool photoRenderedSinceDispatch = false;
uint32_t lastPhotoChangeAt = 0;
PhotoService::StartResult photoStartResult =
    PhotoService::StartResult::kInvalidManifest;

ntfyconfig::Config* ntfyRuntimeConfig = nullptr;

const ntfyconfig::Config& loadNtfyConfig(bool) {
  static const ntfyconfig::Config emptyConfig;
  if (ntfyRuntimeConfig == nullptr) {
    ntfyRuntimeConfig = new (std::nothrow) ntfyconfig::Config();
  }
  if (ntfyRuntimeConfig == nullptr) {
    Serial.println("[NTFY_CONFIG] allocation failed; client disabled");
    return emptyConfig;
  }
  *ntfyRuntimeConfig = ntfyconfig::Config{};
  char* buffer = new (std::nothrow) char[ntfyconfig::kMaxConfigBytes];
  if (!buffer) return emptyConfig;
  const size_t read = storage::service(storage::Ntfy, buffer, ntfyconfig::kMaxConfigBytes);
  *ntfyRuntimeConfig = ntfyconfig::Parse(buffer, read);
  delete[] buffer;
  if (!ntfyRuntimeConfig->valid) {
    Serial.println("[NTFY_CONFIG] invalid; client disabled");
  } else {
    Serial.printf("[NTFY_CONFIG] loaded host_len=%u inbox_len=%u\n",
                  static_cast<unsigned>(std::strlen(ntfyRuntimeConfig->baseUrl)),
                  static_cast<unsigned>(std::strlen(ntfyRuntimeConfig->inboxTopic)));
  }
  return *ntfyRuntimeConfig;
}

uint8_t touchTransfer(uint8_t output) {
  uint8_t input = 0;
  for (uint8_t mask = 0x80; mask != 0; mask >>= 1) {
    digitalWrite(pins::kTouchMosi, (output & mask) ? HIGH : LOW);
    delayMicroseconds(1);
    digitalWrite(pins::kTouchClock, HIGH);
    input = static_cast<uint8_t>((input << 1) | digitalRead(pins::kTouchMiso));
    digitalWrite(pins::kTouchClock, LOW);
    delayMicroseconds(1);
  }
  return input;
}

uint16_t readTouchChannel(uint8_t command) {
  digitalWrite(pins::kTouchChipSelect, LOW);
  touchTransfer(command);
  const uint16_t value =
      static_cast<uint16_t>((touchTransfer(0) << 8) | touchTransfer(0));
  digitalWrite(pins::kTouchChipSelect, HIGH);
  return (value >> 3) & 0x0FFF;
}

bool readTouchPoint(uint16_t& screenX, uint16_t& screenY) {
  if (digitalRead(pins::kTouchInterrupt) != LOW) {
    return false;
  }
  uint32_t rawX = 0;
  uint32_t rawY = 0;
  constexpr uint8_t kSamples = 6;
  for (uint8_t sample = 0; sample < kSamples; ++sample) {
    rawX += readTouchChannel(0xD0);
    rawY += readTouchChannel(0x90);
  }
  rawX /= kSamples;
  rawY /= kSamples;
  if (rawX < 100 || rawX > 4000 || rawY < 100 || rawY > 4000) {
    return false;
  }
  const int32_t mappedX =
      20 + (static_cast<int32_t>(rawY) - 429) * (299 - 20) / (3592 - 429);
  const int32_t mappedY =
      20 + (static_cast<int32_t>(rawX) - 510) * (219 - 20) / (3555 - 510);
  // The panel is mounted 180 degrees from the orientation this calibration was
  // captured for (display.setRotation(1)), so mirror both logical axes after
  // the existing raw-to-logical mapping instead of re-deriving the calibration.
  const int32_t clampedX = constrain(mappedX, 0, 319);
  const int32_t clampedY = constrain(mappedY, 0, 239);
  screenX = static_cast<uint16_t>(319 - clampedX);
  screenY = static_cast<uint16_t>(239 - clampedY);
  return true;
}

void touchTask(void*) {
  touchlogic::Debouncer debounce;
  uint32_t last = micros();
  for (;;) {
    const uint32_t sampled = micros();
    const uint32_t gap = sampled - last;
    last = sampled;
    if (gap > samplePeakUs.load()) samplePeakUs.store(gap);
    ++sampleCount;
    uint16_t x = 0;
    uint16_t y = 0;
    touchlogic::Event event;
    const uint32_t now = millis();
    ntfyClient.sampleHeapDiagnostics();
#if defined(MATEJA_NTFY_ARCH_BENCHMARK)
    ntfybench::sample();
    if (ntfybench::injectAtMs && int32_t(now-ntfybench::injectAtMs)>=0) {
      ntfybench::injectAtMs = 0;
      if (screenMode == ScreenMode::Home) {
        ntfybench::injectedCaptureMs = now;
        const QueuedTouchTap injected{250, 120, 60, now, now};
        const bool ok = xQueueSend(touchTapQueue, &injected, 0) == pdPASS;
        Serial.printf("{\"bench\":\"input_queued\",\"source\":\"injected\",\"capture_ms\":%lu,\"ok\":%s}\n",
          (unsigned long)now, ok ? "true":"false");
      }
    }
#endif
    if (debounce.sample(readTouchPoint(x, y), x, y, now, event)) {
      const QueuedTouchTap queued{event.x, event.y, event.durationMs,
                                  now - event.durationMs, now};
      if (xQueueSend(touchTapQueue, &queued, 0) != pdPASS) {
        Serial.println("[TOUCH] dropped reason=queue_full");
      }
    }
    touchIsStable = debounce.stable();
    touchDownX = debounce.x();
    touchDownY = debounce.y();
    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

#ifndef MATEJA_BETA_REVISION
void runAudioDiagnostic();
void runFocusedAudioTest();
void runFrequencySweep();
void inspectAudioFiles();
#endif
int minutesUntilNextScheduledAlarm();

// Preview is a separate, local UI action: never create an alarm origin,
// alter the scheduler, or write selection/config. Pause NTFY cooperatively
// before admission; actual scheduled/test alarm always outranks preview.
bool soundPreviewAllowed() {
  return screenMode == ScreenMode::LocalSound && !brightness.screenBlanked() &&
      alarmService.state() == alarmclock::AlarmState::Armed &&
      clockTime.snapshot().valid && minutesUntilNextScheduledAlarm() > 2 &&
      sdIsMounted && pendingReset == PendingReset::None &&
      !wavPendingBytes && !uploadPendingBytes && !setupPortal.active() &&
      (!otaService || (!otaService->needsNetworkExclusivity() && !otaService->rebootPending())) &&
      (!immichSync || (!immichSync->ownsNetwork() &&
                       immichSync->processingQuiescent() &&
                       !immichSync->needsProcessingMemoryExclusivity()));
}

bool soundPreviewActive() {
  return soundPreviewRequest.pending() || alarmAudio.previewActive();
}
bool soundPreviewFailed() { return soundPreviewRequest.failed() || alarmAudio.previewFailed(); }
void cancelSoundPreview() {
  if(soundPreviewActive())soundSelectionGrace.note(millis());
  soundPreviewRequest.cancel();
  alarmAudio.stopPreview();
  alarmAudio.clearPreviewFailure();
}
bool requestSoundPreview(const soundlogic::Choice& choice) {
  cancelSoundPreview();
  if (!soundPreviewAllowed() || alarmAudio.isPlaying()) {
    soundPreviewRequest.fail();
    return false;
  }
  soundPreviewChoice = choice;
  soundSelectionGrace.note(millis());
  soundPreviewRequest.queue(millis());
  ntfyClient.setPaused(true);
  return true;
}

void updateSoundPreview() {
  if (!soundPreviewActive()) return;
  const bool allowed = soundPreviewAllowed();
  if (!allowed) {
    cancelSoundPreview();
    return;
  }
  if (!soundPreviewRequest.pending()) return;
  const bool ready = ntfyClient.quiescent() &&
      networkLease().owner() == NetworkOwner::None;
  const auto action = soundPreviewRequest.poll(millis(), allowed, ready);
  if (action == soundpreview::PendingAction::Cancel) {
    cancelSoundPreview();
  } else if (action == soundpreview::PendingAction::Timeout) {
    soundPreviewRequest.fail();
  } else if (action == soundpreview::PendingAction::Begin) {
    if (alarmAudio.startPreview(soundPreviewChoice, lastVolume <= 100 ? lastVolume : alarmService.config().volume)) {
      soundSelectionGrace.note(millis());
      soundPreviewRequest.began();
    }
    else
      soundPreviewRequest.fail();
  } else {
    ntfyClient.setPaused(true);
  }
}

void markPhotoChanged() { lastPhotoChangeAt = millis(); }

alarmaudit::Origin auditOrigin(alarmclock::AlarmOrigin origin) {
  switch (origin) {
    case alarmclock::AlarmOrigin::Scheduled:
      return alarmaudit::Origin::Scheduled;
    case alarmclock::AlarmOrigin::Test:
      return alarmaudit::Origin::Test;
    default:
      return alarmaudit::Origin::None;
  }
}

alarmaudit::ConfirmState guardConfirmState() {
  switch (alarmSwitchGuard.state()) {
    case alarmswitch::State::kConfirming:
      return alarmaudit::ConfirmState::Pending;
    case alarmswitch::State::kConfirmed:
      return alarmaudit::ConfirmState::ConfirmedSwitch;
    case alarmswitch::State::kRejected:
      return alarmaudit::ConfirmState::BounceRejected;
    case alarmswitch::State::kTimedOut:
      return alarmaudit::ConfirmState::TimedOut;
    case alarmswitch::State::kProtecting:
      return alarmaudit::ConfirmState::Idle;
    case alarmswitch::State::kIdle:
    default:
      return alarmaudit::ConfirmState::NotApplicable;
  }
}

void markAlarmAuditDirty() { alarmAuditDirty = true; }

// Writes the single most recent lifecycle record to /clock/alarm_audit.json via
// a temp+rename so a power loss never leaves a torn file. Never runs before the
// alarm is audible: SD contention must not delay the first sound.
void persistAlarmAudit() {
#if defined(MATEJA_TINY_PCM_WAV) && defined(MATEJA_NTFY_OWNER_DIAGNOSTIC)
  // Qualification reports over serial; never overwrite the real audit record.
  return;
#endif
  if (!alarmAuditDirty) {
    return;
  }
  // Never touch the SD card while the external WAV is streaming: an audit write
  // would contend with the audio library's header/data reads and silence the
  // alarm. The record stays dirty and is flushed once the WAV stops.
  if (alarmAudio.usingExternalWav() ||
      alarmService.state() == alarmclock::AlarmState::Ringing) {
    return;
  }
  if (!sdIsMounted) {
    return;
  }
  char buffer[alarmaudit::kMaxRecordBytes];
  if (!alarmaudit::serialize(alarmAuditRecord, buffer, sizeof(buffer))) {
    Serial.println("[ALARM_AUDIT] serialize failed");
    return;
  }
  SdArbiter::Guard sd(25);
  if (!sd) {
    return;
  }
  constexpr char kTemporaryPath[] = "/clock/alarm_audit.tmp";
  const char* kPath = fullreset::kAlarmAuditPath;
  if (SD.exists(kTemporaryPath) && !SD.remove(kTemporaryPath)) {
    return;
  }
  File file = SD.open(kTemporaryPath, FILE_WRITE);
  if (!file) {
    return;
  }
  const std::size_t length = std::strlen(buffer);
  const std::size_t written =
      file.write(reinterpret_cast<const std::uint8_t*>(buffer), length);
  file.flush();
  file.close();
  if (written != length) {
    SD.remove(kTemporaryPath);
    return;
  }
  if (SD.exists(kPath) && !SD.remove(kPath)) {
    SD.remove(kTemporaryPath);
    return;
  }
  if (!SD.rename(kTemporaryPath, kPath)) {
    SD.remove(kTemporaryPath);
    return;
  }
  alarmAuditDirty = false;
}

// Samples runtime state into the audit record while Ringing. Only transitions
// mark the record dirty, so the file is written a handful of times per episode.
void syncAlarmAuditRuntime() {
  if (alarmService.state() != alarmclock::AlarmState::Ringing) {
    return;
  }
  bool changed = false;
  if (immichSync != nullptr) {
    const char* name = immichSync->workerStateName();
    if (std::strcmp(alarmAuditRecord.workerState, name) != 0) {
      std::snprintf(alarmAuditRecord.workerState,
                    sizeof(alarmAuditRecord.workerState), "%s", name);
      changed = true;
    }
    const uint32_t token = immichSync->workerJobToken();
    if (alarmAuditRecord.workerToken != token) {
      alarmAuditRecord.workerToken = token;
      changed = true;
    }
    if (!alarmAuditRecord.photoCancelResultKnown &&
        immichSync->processingQuiescent()) {
      alarmAuditRecord.photoCancelResultKnown = true;
      alarmAuditRecord.photoCancelResultQuiescent = true;
      alarmAuditRecord.photoCancelResultAtMs = millis();
      changed = true;
    }
  }
  const SdArbiter::Diagnostics diag = SdArbiter::diagnostics();
  const char* sdState = diag.owned ? "owned" : "free";
  if (std::strcmp(alarmAuditRecord.sdArbiterState, sdState) != 0) {
    std::snprintf(alarmAuditRecord.sdArbiterState,
                  sizeof(alarmAuditRecord.sdArbiterState), "%s", sdState);
    changed = true;
  }
  const uint32_t wavMs = alarmAudio.wavStartMs();
  if (wavMs != AlarmAudio::kTimeUnavailable &&
      !alarmAuditRecord.wavConnected) {
    alarmAuditRecord.wavConnected = true;
    alarmAuditRecord.wavConnectedAtMs = wavMs;
    changed = true;
  }
  if (alarmAudio.wavProved() && !alarmAuditRecord.wavProved) {
    const uint32_t provedMs = alarmAudio.wavProvedAtMs();
    if (provedMs != AlarmAudio::kTimeUnavailable) {
      alarmAuditRecord.wavProved = true;
      alarmAuditRecord.wavProvedAtMs = provedMs;
      changed = true;
    }
  }
  const char* path = alarmAudio.audioPath();
  if (path != nullptr && path[0] != '\0' &&
      std::strcmp(alarmAuditRecord.audioPath, path) != 0) {
    std::snprintf(alarmAuditRecord.audioPath,
                  sizeof(alarmAuditRecord.audioPath), "%s", path);
    changed = true;
  }
  // WAV-first: the melody only ever starts as the delayed fallback, so
  // melody_start is set exactly when the fallback path became audible.
  const uint32_t audibleMs = alarmAudio.firstAudibleStartMs();
  if (audibleMs != AlarmAudio::kTimeUnavailable) {
    const uint32_t firstAudibleMs = audibleMs - alarmAuditRecord.ringingEntryAtMs;
    if (alarmAuditRecord.firstAudibleMs == 0 &&
        alarmAuditRecord.ringingEntryAtMs != 0) {
      alarmAuditRecord.firstAudibleMs = firstAudibleMs;
      changed = true;
    }
    if (std::strcmp(alarmAuditRecord.audioPath,
                    "fallback_after_wav_timeout") == 0 &&
        !alarmAuditRecord.melodyStarted) {
      alarmAuditRecord.melodyStarted = true;
      alarmAuditRecord.melodyStartedAtMs = audibleMs;
      changed = true;
    }
  }
  // Record the exact WAV failure once it is final (path established as the
  // fallback, not merely deferred while the worker is busy or still proving).
  const char* reason = alarmAudio.fallbackReason();
  const bool wavFailed = std::strcmp(alarmAuditRecord.audioPath,
                                     "fallback_after_wav_timeout") == 0 &&
                         reason != nullptr &&
                         std::strcmp(reason, "none") != 0;
  if (wavFailed && std::strcmp(alarmAuditRecord.wavFailure, reason) != 0) {
    std::snprintf(alarmAuditRecord.wavFailure,
                  sizeof(alarmAuditRecord.wavFailure), "%s", reason);
    changed = true;
  }
  const alarmaudit::ConfirmState confirm = guardConfirmState();
  if (alarmAuditRecord.confirmState != confirm) {
    alarmAuditRecord.confirmState = confirm;
    changed = true;
  }
  if (changed) {
    markAlarmAuditDirty();
  }
}

const TimeService::Snapshot& schedulerClock();

void captureAlarmAuditOnRinging(uint32_t recognizedAtMs) {
  const TimeService::Snapshot& now = schedulerClock();
  const alarmclock::AlarmConfig& config = alarmService.config();
  alarmAuditRecord = alarmaudit::Record{};
  alarmAuditRecord.origin = auditOrigin(alarmService.origin());
  alarmAuditRecord.occurrenceKey = alarmService.activeOccurrenceKey();
  const auto key = alarmAuditRecord.occurrenceKey;
  alarmAuditRecord.scheduledYear = key ? key / 100000000 : now.year;
  alarmAuditRecord.scheduledMonth = key ? key / 1000000 % 100 : now.month + 1;
  alarmAuditRecord.scheduledDay = key ? key / 10000 % 100 : now.day;
  alarmAuditRecord.scheduledHour = key ? key / 100 % 100 : config.hour;
  alarmAuditRecord.scheduledMinute = key ? key % 100 : config.minute;
  alarmAuditRecord.eligibleEnabled = config.softwareEnabled;
  alarmAuditRecord.eligibleDay =
      key != 0 || (now.weekday >= 0 && now.weekday <= 6 &&
                   (config.daysMask & (1U << ((now.weekday + 6) % 7))) != 0);
  alarmAuditRecord.eligibleTimeValid = now.valid;
  alarmAuditRecord.eligibleGate = alarmService.hardwareAllowed();
  alarmAuditRecord.rang = true;
  alarmAuditRecord.ringingEntryAtMs = recognizedAtMs;
  alarmAuditRecord.activeOccurrenceBefore = alarmService.activeOccurrenceKey();
  alarmAuditRecord.handledOccurrenceBefore = alarmService.handledOccurrence();
  alarmAuditRecord.melodyRequested = true;
  alarmAuditRecord.melodyRequestedAtMs = recognizedAtMs;
  alarmAuditRecord.wavRequested = true;
  alarmAuditRecord.wavRequestedAtMs = recognizedAtMs;
  std::snprintf(alarmAuditRecord.wavFailure,
                sizeof(alarmAuditRecord.wavFailure), "none");
  alarmAuditRecord.photoCancelRequested = true;
  alarmAuditRecord.photoCancelRequestedAtMs = recognizedAtMs;
  if (immichSync != nullptr) {
    std::snprintf(alarmAuditRecord.workerState,
                  sizeof(alarmAuditRecord.workerState), "%s",
                  immichSync->workerStateName());
    alarmAuditRecord.workerToken = immichSync->workerJobToken();
  } else {
    std::snprintf(alarmAuditRecord.workerState,
                  sizeof(alarmAuditRecord.workerState), "none");
  }
  alarmAuditRecord.confirmState = alarmaudit::ConfirmState::Idle;
  alarmSwitchGuard.beginRinging(recognizedAtMs);
  lastProcessedSwitchSequence = rtcLink.switchObservationSequence();
  markAlarmAuditDirty();
}

void recordSwitchObservation(bool on, std::uint32_t sequence,
                             std::uint32_t atMs, bool fromStatus) {
  alarmaudit::SwitchObservation observation;
  observation.valid = true;
  observation.sequence = sequence;
  observation.atMs = atMs;
  observation.on = on;
  observation.fromStatus = fromStatus;
  alarmAuditRecord.lastSwitch = observation;
  if (on) {
    ++alarmAuditRecord.onObservationCount;
  } else {
    ++alarmAuditRecord.offObservationCount;
    if (!alarmAuditRecord.firstOff.valid) {
      alarmAuditRecord.firstOff = observation;
    }
  }
  markAlarmAuditDirty();
}

void showHome() {
  if(anniversaryPreview.active())anniversaryPreview.cancel();
  volumeOverlayVisible = volumeOverlayDirty = false;
  screenMode = ScreenMode::Home;
  homeScreen.refresh();
  markPhotoChanged();
  DIAG_PRINTF("[SCREEN] home free_heap=%u\n", ESP.getFreeHeap());
}

#if defined(MATEJA_TINY_PCM_WAV) && defined(MATEJA_NTFY_OWNER_DIAGNOSTIC)
int tinyTestVolume = -1;
uint32_t tinyTestLimitMs = 0;
uint32_t tinyTestStartedMs = 0;
#endif
#if defined(MATEJA_RTC_SCHEDULE_DIAGNOSTIC)
bool rtcTestSchedule = false;
bool rtcTestOnline = false;
uint32_t rtcTestRingLimitMs = 12000;
bool rtcTestInvalidWav = false;
bool rtcTestOwnsFixture = false;
uint32_t rtcTestRingStartedMs = 0;
std::int64_t rtcTestPhotoEpoch = 0;
uint32_t rtcTestPhotoSecondStartedMs = 0;
constexpr char kRtcTestInvalidWavPath[] = "/clock/tiny-schedule-invalid-8eac.wav";
#endif
#if defined(MATEJA_GRACE_DIAGNOSTIC)
bool graceRealClock = false;
TimeService::Snapshot graceClock;
#endif

const TimeService::Snapshot& schedulerClock() {
#if defined(MATEJA_GRACE_DIAGNOSTIC)
  if (!graceRealClock) return graceClock;
#endif
  return clockTime.snapshot();
}

bool tinyWavCanOverlapTls(NetworkOwner owner) {
#if defined(MATEJA_TINY_PCM_WAV)
  // Let a cancelling TLS owner unwind in parallel only if current heap
  // also admits Tiny WAV. Never stop its socket from the alarm path.
  return (owner == NetworkOwner::Ntfy || owner == NetworkOwner::Ota ||
          ((owner == NetworkOwner::Setup||owner==NetworkOwner::LocalMemory) && !setupPortal.active())) && ntfyClient.paused() &&
         tinywav::startupMemoryAvailable();
#else
  (void)owner;
  return false;
#endif
}

#ifdef MATEJA_UI_ACCEPTANCE
bool uiRamScheduled = false;
uint32_t uiAlarmStartedAt = 0;
#endif
void showRinging() {
  brightness.setPowerPercent(100);
  batterySaver.activity(millis());
  const uint32_t recognizedAtMs = millis();
#ifdef MATEJA_UI_ACCEPTANCE
  if (uiRamScheduled || alarmService.origin()==alarmclock::AlarmOrigin::Test)
    uiAlarmStartedAt=recognizedAtMs;
#endif
  cancelSoundPreview();
  setupPortal.preempt();
#if defined(MATEJA_RTC_SCHEDULE_DIAGNOSTIC)
  if (rtcTestSchedule && alarmService.origin() == alarmclock::AlarmOrigin::Scheduled) {
    rtcTestRingStartedMs = recognizedAtMs;
    if (rtcTestInvalidWav) alarmAudio.setDiagnosticWavPath(kRtcTestInvalidWavPath);
    Serial.printf("[RTC_DIAG] scheduled recognition epoch=%lld rtc=%lld monotonic_ms=%lu\n",
                  static_cast<long long>(schedulerClock().epochSeconds),
                  static_cast<long long>(rtcLink.estimatedRtcEpoch()),
                  static_cast<unsigned long>(recognizedAtMs));
  }
#endif
  ntfyClient.setPaused(true); // Request owner cleanup; never stop its socket here.
  if (immichSync != nullptr) {
    immichSync->requestProcessingCancel("alarm");
  }
  captureAlarmAuditOnRinging(recognizedAtMs);
  if (brightness.screenBlanked()) {
    brightness.wakeScreen();
    DIAG_PRINTLN("[DISPLAY] wake alarm");
  }
  anniversaryPreview.cancel();
  screenMode = ScreenMode::Ringing;
  volumeOverlayVisible = volumeOverlayDirty = false;
  const alarmclock::AlarmConfig& config = alarmService.config();
  const TimeService::Snapshot& now = clockTime.snapshot();
  const bool workerQuiescent = immichSync == nullptr ||
                                immichSync->processingQuiescent();
  uint8_t volume = config.volume;
#if defined(MATEJA_TINY_PCM_WAV) && defined(MATEJA_NTFY_OWNER_DIAGNOSTIC)
  if (alarmService.origin() == alarmclock::AlarmOrigin::Test && tinyTestVolume >= 0) {
    volume = static_cast<uint8_t>(tinyTestVolume);
    tinyTestStartedMs = recognizedAtMs;
  }
#endif
  const auto networkOwner = networkLease().owner();
  const bool fullyQuiescent = workerQuiescent && ntfyClient.quiescent() &&
                              networkOwner == NetworkOwner::None;
  alarmAudio.startForWorkerCancellation(
      volume, fullyQuiescent || (workerQuiescent && tinyWavCanOverlapTls(networkOwner)),
      recognizedAtMs);
#if defined(MATEJA_TINY_PCM_WAV) && defined(MATEJA_NTFY_OWNER_DIAGNOSTIC)
  const uint32_t drawStarted = micros();
#endif
  ringingScreen.draw(now.valid, now.hour, now.minute, config.snoozeMinutes,
                      [] { alarmAudio.update(); });
#if defined(MATEJA_TINY_PCM_WAV) && defined(MATEJA_NTFY_OWNER_DIAGNOSTIC)
  Serial.printf("[TINY_DIAG] draw_us=%lu startup_ms=%lu stack_free=%u network_owner=%u\n",
                static_cast<unsigned long>(micros() - drawStarted),
                static_cast<unsigned long>(alarmAudio.recognitionToWavMs()),
                static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)),
                static_cast<unsigned>(networkOwner));
#endif
  const uint32_t audibleMs = alarmAudio.recognitionToAudibleMs();
  if (audibleMs == AlarmAudio::kTimeUnavailable) {
    Serial.printf("[PHOTO_WORKER] alarm recognized core=%d audible_ms=pending\n",
                  xPortGetCoreID());
  } else {
    Serial.printf("[PHOTO_WORKER] alarm recognized core=%d audible_ms=%lu\n",
                  xPortGetCoreID(), static_cast<unsigned long>(audibleMs));
  }
  DIAG_PRINTF("[SCREEN] ringing free_heap=%u\n", ESP.getFreeHeap());
}

void showSnoozedHome(const char* inputLog) {
  alarmAudio.stop();
  // Snooze is bedtime: use the existing manual night-mode blank, not
  // a saved brightness setting or a battery blank that can auto-wake.
  brightness.blankScreen();
  showHome();
  Serial.println("[SNOOZE_UI] active");
  if (inputLog != nullptr) {
    Serial.println(inputLog);
  }
}

// Centralized alarm-ending wrappers: every path that stops or snoozes an alarm
// records its explicit source in the audit record before/after the underlying
// AlarmService call, so a handled occurrence always has a recorded reason.
bool stopAlarm(alarmaudit::StopSource source) {
  const auto state = alarmService.state();
  if (state != alarmclock::AlarmState::Ringing &&
      state != alarmclock::AlarmState::Snoozed) return false;
  // Release the audio/SD owner before AlarmService persists a handled occurrence.
  alarmAudio.stop();
  if (alarmAuditRecord.ringingEntryAtMs == 0) {
    alarmAuditRecord.activeOccurrenceBefore = alarmService.activeOccurrenceKey();
    alarmAuditRecord.handledOccurrenceBefore = alarmService.handledOccurrence();
  }
  const alarmaudit::ConfirmState confirm = guardConfirmState();
  if (!alarmService.stop(clockTime.snapshot())) {
    return false;
  }
  alarmSwitchGuard.end();
  alarmAuditRecord.stopSource = source;
  alarmAuditRecord.confirmState = confirm;
  alarmAuditRecord.activeOccurrenceAfter = alarmService.activeOccurrenceKey();
  alarmAuditRecord.handledOccurrenceAfter = alarmService.handledOccurrence();
  markAlarmAuditDirty();
  persistAlarmAudit();
  Serial.printf(
      "[ALARM_END] kind=stop source=%s confirm=%s handled_after=%lld "
      "active_after=%lld\n",
      alarmaudit::stopSourceName(source),
      alarmaudit::confirmStateName(alarmAuditRecord.confirmState),
      static_cast<long long>(alarmAuditRecord.handledOccurrenceAfter),
      static_cast<long long>(alarmAuditRecord.activeOccurrenceAfter));
  return true;
}

bool snoozeAlarm(alarmaudit::SnoozeSource source) {
  if (alarmAuditRecord.ringingEntryAtMs == 0) {
    alarmAuditRecord.activeOccurrenceBefore = alarmService.activeOccurrenceKey();
    alarmAuditRecord.handledOccurrenceBefore = alarmService.handledOccurrence();
  }
  const alarmaudit::ConfirmState confirm = guardConfirmState();
  if (!alarmService.snooze(clockTime.snapshot())) {
    return false;
  }
  alarmSwitchGuard.end();
  alarmAuditRecord.snoozeSource = source;
  alarmAuditRecord.confirmState = confirm;
  alarmAuditRecord.activeOccurrenceAfter = alarmService.activeOccurrenceKey();
  alarmAuditRecord.handledOccurrenceAfter = alarmService.handledOccurrence();
  markAlarmAuditDirty();
  showSnoozedHome(nullptr);
  persistAlarmAudit();
  DIAG_PRINTF("[ALARM_END] kind=snooze source=%s\n",
                alarmaudit::snoozeSourceName(source));
  return true;
}

void endAlarmBySwitch(alarmswitch::Decision decision) {
  DIAG_PRINTF("[INPUT] switch=off decision=%s\n",
                decision == alarmswitch::Decision::kConfirmed ? "confirmed"
                                                              : "immediate");
  if (alarmService.state() == alarmclock::AlarmState::Ringing ||
      alarmService.state() == alarmclock::AlarmState::Snoozed) {
    stopAlarm(alarmaudit::StopSource::ConfirmedPhysicalSwitch);
  }
  alarmSwitchGuard.end();
  alarmService.setHardwareAllowed(false);
  DIAG_PRINTLN("[INPUT] switch=off alarms_blocked");
  if (screenMode == ScreenMode::Ringing) {
    showHome();
  } else if (screenMode == ScreenMode::Home && home::allowHomeDraw(brightness.screenBlanked())) {
    homeScreen.refreshAlarm();
  } else if (screenMode == ScreenMode::AlarmSettings) {
    alarmSettings.setHardwareAllowed(false);
  }
}

void handleSwitchDecision(alarmswitch::Decision decision) {
  switch (decision) {
    case alarmswitch::Decision::kConfirmed:
    case alarmswitch::Decision::kImmediate:
      endAlarmBySwitch(decision);
      break;
    case alarmswitch::Decision::kBounceRejected:
      alarmAuditRecord.confirmState = alarmaudit::ConfirmState::BounceRejected;
      markAlarmAuditDirty();
      DIAG_PRINTLN("[INPUT] switch bounce rejected; alarm continues");
      break;
    case alarmswitch::Decision::kTimedOut:
      alarmAuditRecord.confirmState = alarmaudit::ConfirmState::TimedOut;
      markAlarmAuditDirty();
      DIAG_PRINTLN("[INPUT] switch confirmation timeout; alarm continues");
      break;
    default:
      break;
  }
}

void showMessagesList() {
  screenMode = ScreenMode::MessagesList;
  messagesListScreen.draw();
  Serial.printf("[SCREEN] messages_list free_heap=%u\n", ESP.getFreeHeap());
}

// Production invitation and the read-only preview share the exact visual
// renderer; only the date label, counts and top-right action differ.
void drawAnniversaryInvitationView(const char* label,int months,unsigned count,bool preview){
  using namespace clockui;
  display.fillScreen(background);
  button(display,266,8,44,40,panel);
  if(preview){font(unicodeText,u8g2_font_helvB14_te,ink,panel);center(unicodeText,288,34,"X");}
  else envelope(display,277,20);
  font(unicodeText,u8g2_font_6x12_te,muted);center(unicodeText,160,29,label);
  heart(display,160,52,9);
  font(unicodeText,u8g2_font_helvB18_te);center(unicodeText,160,102,u8"Najini spomini");
  char value[64];font(unicodeText,u8g2_font_helvR12_te,muted);
  if(months>=0){snprintf(value,sizeof(value),"%d mesecev skupaj",months);center(unicodeText,160,127,value);}
  if(count){font(unicodeText,u8g2_font_helvB14_te,rose);snprintf(value,sizeof(value),u8"Novih spominov: %u",count);center(unicodeText,160,162,value);}
  else center(unicodeText,160,162,u8"Za zdaj še ni novih spominov");
  button(display,22,187,276,43,rose);font(unicodeText,u8g2_font_helvB14_te,background,rose);
  center(unicodeText,160,215,count?u8"Poglej spomine":"V redu");
}
void drawAnniversaryInvitation() {
  screenMode=ScreenMode::AnniversaryInvitation;
  const auto& now=clockTime.snapshot();const char* month=home::slovenianMonth(now.month);
  char label[32];if(now.valid&&month)snprintf(label,sizeof(label),"11. %s",month);else snprintf(label,sizeof(label),"Mesečnica");
  const auto localDate=anniversary::fromLocalSnapshot(now.valid,now.year,now.month,now.day,now.hour,now.minute);
  drawAnniversaryInvitationView(label,anniversary::completedCalendarMonths(anniversaryState.relationshipDate(),localDate),anniversaryState.revealCount(),false);
  anniversaryNextPollMs=millis()+batterySaver.optionalInterval(anniversary::kInvitationPollMs);
}

void galleryError() {
  drawAnniversaryInvitation();
  display.fillRect(0,180,320,60,clockui::background);
  clockui::button(display,22,187,276,43,clockui::rose);
  clockui::font(unicodeText,u8g2_font_helvB14_te,clockui::background,clockui::rose);
  clockui::center(unicodeText,160,215,"Poskusi znova");
  Serial.println("[ANNIVERSARY] gallery unavailable");
}

void finishGallery() {
  if (!anniversaryState.markViewed()) {
    galleryError();
    return;
  }
  anniversaryGalleryIndex = 0;
  showHome();
}

void drawAnniversaryGalleryControls(unsigned index,unsigned count,bool preview){
  using namespace clockui;
  display.fillRoundRect(preview?80:121,8,preview?160:78,25,8,background);
  font(unicodeText,u8g2_font_helvB10_te,ink);
  char position[24];
  std::snprintf(position,sizeof(position),preview?"Predogled: %u / %u":"%u / %u",index+1,count);
  center(unicodeText,160,25,position);
  display.fillRect(0,195,320,45,background);
  button(display,8,201,58,32,panel);
  arrow(display,37,216,false,index?ink:border);
  button(display,80,201,88,32,panel);
  button(display,181,201,46,32,panel);
  arrow(display,204,216,true,
        index+1<count?ink:border);
  button(display,239,201,73,32,rose);
  font(unicodeText,u8g2_font_helvB12_te,ink,panel);
  center(unicodeText,124,222,"Nazaj");
  font(unicodeText,u8g2_font_helvB12_te,background,rose);
  center(unicodeText,275,222,u8"Končaj");
}

void showAnniversaryGallery() {
  if (anniversaryState.revealCount() == 0) {
    finishGallery();
    return;
  }
  if (anniversaryGalleryIndex >= anniversaryState.revealCount()) {
    anniversaryGalleryIndex = 0;
  }
  if (!photos.renderAssetId(anniversaryState.revealId(anniversaryGalleryIndex))) {
    galleryError();
    return;
  }
  screenMode = ScreenMode::AnniversaryGallery;
  Serial.printf("[ANNIVERSARY] rendered=%u count=%u\n",
                anniversaryGalleryIndex + 1, anniversaryState.revealCount());
  drawAnniversaryGalleryControls(anniversaryGalleryIndex,anniversaryState.revealCount(),false);
}

void drawAnniversarySync() {
  if (brightness.screenBlanked()) return;
  using namespace clockui;
  screenMode = ScreenMode::AnniversarySync;
  display.fillScreen(background);
  heart(display,160,34,7);
  font(unicodeText,u8g2_font_helvB14_te);
  center(unicodeText,160,78,u8"Novi spomini");
  font(unicodeText,u8g2_font_helvR12_te,muted);
  center(unicodeText,160,102,u8"Pripravljam fotografije...");
  char progress[40];
  const unsigned count=immichSync?immichSync->progressAssetCount():0;
  const unsigned index=immichSync?immichSync->progressAssetIndex():0;
  if(!count) strcpy(progress,"Preverjam album...");
  else snprintf(progress,sizeof(progress),"Fotografija %u od %u",
                std::min<unsigned>(index+1,count),count);
  font(unicodeText,u8g2_font_helvB12_te,ink);
  center(unicodeText,160,141,progress);
  display.fillRoundRect(30,155,260,8,4,panel);
  if(count && index) display.fillRoundRect(30,155,
      std::min<unsigned>(260,index*260U/count),8,4,rose);
  if (!count) return;
  const char* stage="Preverjam...";
  if(immichSync && immichSync->workerState()!=PhotoProcessingWorker::State::kIdle)
    stage="Obdelujem...";
  else if(immichSync && immichSync->active() && index<count)
    stage=u8"Prenašam...";
  font(unicodeText,u8g2_font_6x12_te,muted);
  center(unicodeText,160,186,stage);
}

// Foreground local-original upload, independent from anniversary sync.
// A real byte percentage is shown only while transmitting the original.
void drawLocalUpload(const localupload::Progress& p,bool full){
  if(brightness.screenBlanked())return;
  using namespace clockui;
  if(full){display.fillScreen(background);heart(display,160,29,6);font(unicodeText,u8g2_font_helvB14_te);center(unicodeText,160,64,u8"Nalaganje spominov v album");button(display,94,199,132,34,panel);font(unicodeText,u8g2_font_helvB12_te,ink,panel);center(unicodeText,160,221,u8"Prekliči");}
  display.fillRect(15,76,290,113,background);char text[48];font(unicodeText,u8g2_font_helvB12_te,ink);snprintf(text,sizeof(text),"Dodano v album: %u",p.completed);center(unicodeText,160,94,text);
  font(unicodeText,u8g2_font_helvR12_te,muted);
  if(p.item){snprintf(text,sizeof(text),"Fotografija %u/%u · Poskus %u",p.item,p.total,p.attempt);center(unicodeText,160,119,text);}
  const char* stage=p.stage==localupload::Stage::Verify?u8"Preverjam original…":p.stage==localupload::Stage::Album?u8"Preverjam album…":p.stage==localupload::Stage::Associate?u8"Dodajam v album…":p.stage==localupload::Stage::RetryWait?u8"Čakam na ponovni poskus…":u8"Čakam na povezavo…";
  if(p.stage==localupload::Stage::Upload&&p.bytes){const unsigned pct=localupload::percentage(p.uploaded,p.bytes);snprintf(text,sizeof(text),"Prenašam original · %u%%",pct);center(unicodeText,160,146,text);display.fillRoundRect(30,157,260,10,5,panel);if(pct)display.fillRoundRect(30,157,std::max(1U,pct*260U/100U),10,5,rose);snprintf(text,sizeof(text),"%u / %u B",unsigned(p.uploaded),unsigned(p.bytes));font(unicodeText,u8g2_font_6x12_te,muted);center(unicodeText,160,184,text);}
  else center(unicodeText,160,151,stage);
}
// Terminal view is a short, nonblocking acknowledgement of the exact
// confirmed count. Local originals remain on SD even for uncertain results.
void drawLocalUploadSummary(const localupload::Progress& p){
  if(brightness.screenBlanked())return;
  using namespace clockui;
  display.fillScreen(background);heart(display,160,29,6);
  font(unicodeText,u8g2_font_helvB14_te,ink);
  center(unicodeText,160,64,p.reason==localupload::Reason::Success?u8"Spomini so v albumu":u8"Spomini čakajo");
  char text[48];font(unicodeText,u8g2_font_helvB12_te,ink);
  snprintf(text,sizeof(text),"Dodano v album: %u/%u",p.completed,p.total);center(unicodeText,160,98,text);
  const unsigned remaining=p.total>p.completed?p.total-p.completed:0;
  if(remaining){snprintf(text,sizeof(text),"Na uri ostaja: %u",remaining);center(unicodeText,160,125,text);}
  const char* reason=p.reason==localupload::Reason::Memory?u8"Premalo pomnilnika":p.reason==localupload::Reason::Network?u8"Težava pri povezavi ali prenosu":p.reason==localupload::Reason::Timeout?u8"Čas za prenos je potekel":p.reason==localupload::Reason::Rejected?u8"Potreben pregled spominov":p.reason==localupload::Reason::Pending?u8"Čaka na potrditev prenosa":u8"Vse fotografije potrjene";
  font(unicodeText,u8g2_font_helvR12_te,muted);center(unicodeText,160,158,*localupload::detailLabel(p.detail)?localupload::detailLabel(p.detail):reason);
  button(display,94,199,132,34,panel);font(unicodeText,u8g2_font_helvB12_te,ink,panel);center(unicodeText,160,221,u8"V redu");
}
void startOtaTransferScreen(const otatransfer::Progress& p){
  screenMode=ScreenMode::OtaTransfer;volumeOverlayVisible=volumeOverlayDirty=false;
  otaTransferSummary=false;otaTransferLast=p;otaTransferDrawAt=millis();
  if(!brightness.screenBlanked())otaTransferScreen.draw(p,otaService->available(),otaService->error(),true);
}
void updateOtaTransferScreen(bool blocked){
  if(!otaService||blocked||alarmService.state()!=alarmclock::AlarmState::Armed||alarmAudio.isPlaying())return;
  const auto p=otaService->transferProgress();const uint32_t now=millis();
  if(otaService->state()==otalogic::OtaState::kRebootDeferred){if(screenMode==ScreenMode::OtaTransfer)showHome();return;}
  if(screenMode!=ScreenMode::OtaTransfer){if(otatransfer::running(p.stage))startOtaTransferScreen(p);return;}
  if(p.stage==otatransfer::Stage::Idle){showHome();return;}
  if(otaTransferSummary&&otatransfer::running(p.stage)){startOtaTransferScreen(p);return;}
  if(otatransfer::terminal(p.stage)&&!otaTransferSummary){otaTransferSummary=true;otaTransferSummaryAt=now;}
  if(otaTransferSummary&&now-otaTransferSummaryAt>=otatransfer::kSummaryMs){showHome();return;}
  if(!brightness.screenBlanked()&&(p.stage!=otaTransferLast.stage||(now-otaTransferDrawAt>=otatransfer::kDrawIntervalMs&&otatransfer::changed(p,otaTransferLast)))){
    otaTransferLast=p;otaTransferDrawAt=now;otaTransferScreen.draw(p,otaService->available(),otaService->error(),false);
  }
}

void showMessageDetail(std::size_t index) {
  screenMode = ScreenMode::MessageDetail;
  messageDetail.open(index);
  messageDetail.draw();
  ntfyClient.requestAck();
  Serial.printf("[SCREEN] message_detail idx=%u free_heap=%u\n",
                static_cast<unsigned>(index), ESP.getFreeHeap());
}

void drawAnniversaryPreviewInvitation(){
  if(brightness.screenBlanked())return;
  screenMode=ScreenMode::AnniversaryPreviewInvitation;
  const auto& now=clockTime.snapshot();auto next=anniversary::fromLocalSnapshot(now.valid,now.year,now.month,now.day);
  char label[40]="PREDOGLED";
  if(next.valid){if(next.day>=anniversary::kAnniversaryDay){if(++next.month>12){next.month=1;++next.year;}}next.day=anniversary::kAnniversaryDay;
    const char* month=home::slovenianMonth(next.month-1);if(month)snprintf(label,sizeof(label),"Predogled: 11. %s",month);}
  drawAnniversaryInvitationView(label,anniversary::completedCalendarMonths(anniversaryState.relationshipDate(),next),anniversaryPreview.count(),true);
}
void showAnniversaryPreviewGallery(){
  if(brightness.screenBlanked())return;
  char id[40]{};const char* status=nullptr;
  if(!anniversaryPreview.gallery()||!localmem::galleryItem(anniversaryPreview.index(),true,id,status)||!photos.renderAssetId(id)){
    anniversaryPreview.back();drawAnniversaryPreviewInvitation();
    clockui::button(display,22,187,276,43,clockui::panel);clockui::font(unicodeText,u8g2_font_helvB12_te,clockui::ink);clockui::center(unicodeText,160,215,u8"Slika ni na voljo · poskusi znova");return;
  }
  screenMode=ScreenMode::AnniversaryPreviewGallery;
  drawAnniversaryGalleryControls(anniversaryPreview.index(),anniversaryPreview.count(),true);
}
void closeAnniversaryPreview(){anniversaryPreview.cancel();showHome();}
bool handleAnniversaryPreviewTap(uint16_t x,uint16_t y){
  if(!anniversaryPreview.active())return false;
  if(screenMode==ScreenMode::AnniversaryPreviewInvitation){
    if(x>=260&&y<=60){closeAnniversaryPreview();return true;}
    if(y>=187&&x>=22&&x<298){if(anniversaryPreview.open())showAnniversaryPreviewGallery();else closeAnniversaryPreview();}
    return true;
  }
  if(screenMode==ScreenMode::AnniversaryPreviewGallery){
    if(x>=235&&y>=195)closeAnniversaryPreview();
    else if(x>=75&&x<175&&y>=195){anniversaryPreview.back();drawAnniversaryPreviewInvitation();}
    else {anniversaryPreview.move(x<display.width()/2);showAnniversaryPreviewGallery();}
    return true;
  }
  return false;
}
bool realAnniversaryTakesPriority(){
  if(!anniversaryStateReady)return true;
  const auto& now=clockTime.snapshot();const auto today=anniversary::fromLocalSnapshot(now.valid,now.year,now.month,now.day,now.hour,now.minute);
  return anniversaryState.pending()||anniversaryState.invitationReady()||anniversary::anniversaryDue(anniversaryState.relationshipDate(),today,anniversaryState.monthKey());
}

bool requestSetup(bool restart = false) {
  const bool ota = otaService && (otaService->needsNetworkExclusivity() ||
                                  otaService->rebootPending());
  const bool alarm = alarmService.state() != alarmclock::AlarmState::Armed ||
                     alarmAudio.isPlaying();
  if (!setupPortal.request(ota, alarm, restart)) return false;
  if (otaService) otaService->cancelPortalRequest();
  PortalServices::capture();
  screenMode = ScreenMode::PhoneSetup;
  return true;
}

// Local melody navigation has a draft only; storage is written exclusively
// by the explicit Save action. Preview uses the separate audio lifecycle.
bool localSoundSafe() {
  return alarmService.state()==alarmclock::AlarmState::Armed &&
         minutesUntilNextScheduledAlarm()>2;
}
const char* localSoundNetworkHint() {
  if(alarmService.state()!=alarmclock::AlarmState::Armed || minutesUntilNextScheduledAlarm()<=kOtaAlarmSafetyMinutes)
    return u8"Budilka ima prednost";
  if(!clockTime.snapshot().valid || !clockTime.wifiConnected() || WiFi.status()!=WL_CONNECTED || setupPortal.active() || !setupPortal.stationRestored())
    return u8"Wi-Fi ali čas ni na voljo";
  if(alarmAudio.isPlaying())return u8"Počakaj na predogled";
  if(!otaService||!otaService->canQueuePortalRequest())return u8"Počakaj na prenos";
  return "";
}
bool localSoundNetworkEligible() {return !*localSoundNetworkHint();}

void refreshLocalSoundInstalled() {
  if(!localSoundSafe() || alarmAudio.isPlaying()) {soundSettingsScreen.setError(true);return;}
  bool truncated=false; size_t total=0;
  auto n=alarmAudio.listSoundsPage(soundSettingsScreen.choices(),SoundSettingsScreen::capacity(),
                                   soundSettingsScreen.pageOffset(),total,truncated);
  if(total && soundSettingsScreen.pageOffset()>=total) {
    soundSettingsScreen.resetPage();
    n=alarmAudio.listSoundsPage(soundSettingsScreen.choices(),SoundSettingsScreen::capacity(),0,total,truncated);
  }
  soundSettingsScreen.setChoices(n,total,truncated);soundSettingsScreen.setScanning(alarmAudio.soundIndexScanning());
}
void refreshLocalSoundCatalogMarkers() {
  soundSettingsScreen.syncCatalogPage();
  if(!localSoundSafe()||alarmAudio.isPlaying()||!otaService||otaService->needsNetworkExclusivity())return;
  for(size_t row=0;row<SoundSettingsScreen::capacity();++row) {
    const auto* entry=otaService->catalogEntry(soundSettingsScreen.pageOffset()+row);
    soundlogic::Choice choice{};
    if(entry){snprintf(choice.id,sizeof(choice.id),"%s",entry->id);snprintf(choice.version,sizeof(choice.version),"%s",entry->version);}
    soundSettingsScreen.setCatalogInstalled(row,entry&&alarmAudio.soundInstalled(choice));
  }
}
char localSoundLastState[32]{};
size_t localSoundLastCatalogCount=0;
int localSoundLastFreshness=-1;
bool localSoundLastPreview=false,localSoundLastPreviewFailure=false,localSoundLastEligible=false;
const char* localSoundLastHint="";
void drawLocalSound() {
  // A full 320x240 TFT repaint costs >130 ms on the actual device. Preview
  // audio has only ~46 ms DMA coverage. Draw queued state before it starts,
  // then defer status/eligibility repaint until playback has stopped.
  // Touch navigation cancels playback before drawing any different screen.
  if(alarmAudio.previewActive())return;
  const char* status=otaService?otaService->status():"";
  snprintf(localSoundLastState,sizeof(localSoundLastState),"%s",status);
  localSoundLastCatalogCount=otaService?otaService->catalogCount():0;
  localSoundLastFreshness=otaService?static_cast<int>(otaService->catalogFreshness()):-1;
  localSoundLastPreview=soundPreviewActive();localSoundLastPreviewFailure=soundPreviewFailed();
  localSoundLastHint=localSoundNetworkHint();localSoundLastEligible=!*localSoundLastHint;
  soundSettingsScreen.setNetworkHint(localSoundLastHint);
  soundSettingsScreen.draw(status,localSoundLastEligible,localSoundLastPreview,localSoundLastPreviewFailure);
  soundSettingsDrawAt=millis();
}

// Keep the modal action separate so both touch dispatch and its host test
// execute exactly the same routing before the underlying Home controls.
bool handleMessagePopupTap(uint16_t x,uint16_t y){
  if(screenMode!=ScreenMode::Home||!messagePopup.active())return false;
  std::size_t index=0;
  const auto action=messagePopup.takeTap(x,y,index);
  if(action==MessagePopup::Tap::Open)showMessageDetail(index);
  else {volumeOverlayVisible=volumeOverlayDirty=false;homeScreen.refresh();}
  return true;
}

void handleTap(uint16_t x, uint16_t y, uint32_t duration) {
  batterySaver.activity(millis());
  brightness.setPowerPercent(batterySaver.brightnessPercent(millis(),screenMode==ScreenMode::Ringing||setupPortal.active()||(screenMode==ScreenMode::LocalUpload||screenMode==ScreenMode::OtaTransfer)||alarmAudio.isPlaying()||monthlySyncActive()||browsingMemories()||(otaService&&otaService->needsNetworkExclusivity())));
  if (brightness.screenBlanked()) {
    brightness.wakeScreen();
    DIAG_PRINTLN("[DISPLAY] wake touch");
    if(screenMode==ScreenMode::OtaTransfer&&otaService){otaTransferScreen.draw(otaService->transferProgress(),otaService->available(),otaService->error(),true);}
    else if (screenMode==ScreenMode::LocalUpload) {const auto p=PortalServices::uploadBatchProgress();if(p.active)drawLocalUpload(p,true);else if(p.summary)drawLocalUploadSummary(p);else showHome();}
    else if(screenMode==ScreenMode::AnniversaryPreviewInvitation)drawAnniversaryPreviewInvitation();
    else if(screenMode==ScreenMode::AnniversaryPreviewGallery)showAnniversaryPreviewGallery();
    else if (monthlySyncActive()) {
      drawAnniversarySync();
    } else if (anniversaryStateReady && anniversaryState.invitationReady()) {
      drawAnniversaryInvitation();
    } else if (screenMode == ScreenMode::Home) {
      // The sleeping display retains its old photo; refresh current time and
      // state once on wake, selecting at most one new photo if due.
      const auto action=home::homeWakeAction(
          photoStartResult==PhotoService::StartResult::kReady,
          millis(),lastPhotoChangeAt,kSlideshowIntervalMs);
      if(action==home::HomeWakeAction::NextPhoto){
        markPhotoChanged();
        photoRenderedSinceDispatch=true;
        if(!homeScreen.randomPhoto())homeScreen.refresh();
      }else{
        homeScreen.refresh();
      }
    }
    return;
  }
  if (screenMode == ScreenMode::Ringing) {
    const RingingScreen::Action action = ringingScreen.handleTap(x, y);
    if (action == RingingScreen::Action::Snooze) {
      if (snoozeAlarm(alarmaudit::SnoozeSource::Touch)) {
        DIAG_PRINTLN("[INPUT] alarm snoozed");
      }
    } else if (action == RingingScreen::Action::Stop) {
      if (stopAlarm(alarmaudit::StopSource::Touch)) {
        showHome();
        DIAG_PRINTLN("[INPUT] alarm stopped");
      }
    }
    return;
  }
  if(screenMode==ScreenMode::OtaTransfer){if(otaService&&OtaTransferScreen::buttonHit(x,y)){if(otaTransferSummary)showHome();else otaService->cancelTransfer();}return;}
  if (screenMode == ScreenMode::LocalUpload) {if(PortalServices::uploadBatchProgress().summary){PortalServices::cancelUploadBatch();showHome();return;}if(x>=94&&x<=226&&y>=199&&y<=233){PortalServices::cancelUploadBatch();showHome();}return;}
  if (screenMode == ScreenMode::PhoneSetup) {
    if (x >= 175 && y >= 184) setupPortal.closeByUser();
    return;
  }
  if (screenMode == ScreenMode::Settings) {
    if (x < 48 && y < 48) {
      screenMode = ScreenMode::AlarmSettings;
      alarmSettings.setHardwareAllowed(alarmService.hardwareAllowed());
      alarmSettings.draw();
    } else if (x >= 16 && x < 304 && y >= 54 && y < 108) {
      if (!requestSetup()) setupPortal.menu(display, unicodeText, true, home::batteryPercentFromMv(rtcLink.batteryMv()));
    } else if (y>=115 && y<170 && x>=16 && x<108) {
      if (!requestSetup()) setupPortal.menu(display, unicodeText, true, home::batteryPercentFromMv(rtcLink.batteryMv()));
    } else if (y>=115 && y<170 && x>=114 && x<206) {
      screenMode=ScreenMode::LocalOta;localOtaError=false;localOtaDrawAt=0;
      localSettingsScreens.drawOta(MATEJA_CLOCK_VERSION,otaService?otaService->status():"",otaService?otaService->available():"",otaService&&otaService->canQueuePortalRequest(),false);
    } else if(y>=115 && y<170 && x>=212 && x<304) {
      cancelSoundPreview();soundSettingsScreen.reset(alarmAudio.selectedSoundChoice(),otaService);screenMode=ScreenMode::LocalSound;
      soundSelectionGrace.note(millis());ntfyClient.setPaused(true);
      refreshLocalSoundInstalled();drawLocalSound();
    }
    return;
  }
  if (screenMode==ScreenMode::LocalDate) {
    auto action=localSettingsScreens.dateTap(x,y);
    if(action==LocalSettingsScreens::Action::Back) {screenMode=ScreenMode::Settings;setupPortal.menu(display,unicodeText,false,home::batteryPercentFromMv(rtcLink.batteryMv()));return;}
    return;
  }
  if (screenMode==ScreenMode::LocalOta) {
    auto action=localSettingsScreens.otaTap(x,y);
    if(action==LocalSettingsScreens::Action::Back) {screenMode=ScreenMode::Settings;setupPortal.menu(display,unicodeText,false,home::batteryPercentFromMv(rtcLink.batteryMv()));return;}
    if(action==LocalSettingsScreens::Action::CheckUpdate) localOtaError=!(otaService&&otaService->requestCheck());
    localSettingsScreens.drawOta(MATEJA_CLOCK_VERSION,otaService?otaService->status():"",otaService?otaService->available():"",otaService&&otaService->canQueuePortalRequest(),localOtaError);localOtaDrawAt=millis();return;
  }
  if(screenMode==ScreenMode::LocalSound) {
    using SoundAction=SoundSettingsScreen::Action;
    auto action=soundSettingsScreen.tap(x,y,localSoundNetworkEligible());
    if(action==SoundAction::Back) {
      cancelSoundPreview();screenMode=ScreenMode::Settings;
      setupPortal.menu(display,unicodeText,false,home::batteryPercentFromMv(rtcLink.batteryMv()));return;
    }
    if(action==SoundAction::Preview) {
      cancelSoundPreview();
      soundSettingsScreen.setError(!requestSoundPreview(soundSettingsScreen.choice()));
    } else if(action==SoundAction::Save) {
      cancelSoundPreview();
      const auto choice=soundSettingsScreen.choice();auto current=alarmAudio.selectedSoundChoice();
      bool success=!strcmp(choice.id,current.id)&&!strcmp(choice.version,current.version);
      if(!success&&localSoundSafe()&&!alarmAudio.isPlaying()&&(!otaService||!otaService->needsNetworkExclusivity()))
        success=alarmAudio.selectSound(choice.id,choice.version[0]?choice.version:nullptr);
      if(success){screenMode=ScreenMode::Settings;setupPortal.menu(display,unicodeText,false,home::batteryPercentFromMv(rtcLink.batteryMv()));return;}
      soundSettingsScreen.setError(true);
    } else if(action==SoundAction::FetchCatalog) {
      cancelSoundPreview();refreshLocalSoundCatalogMarkers();
      if(localSoundNetworkEligible())soundSettingsScreen.setError(!otaService->requestCatalog());
    } else if(action==SoundAction::CatalogPage) {
      cancelSoundPreview();refreshLocalSoundCatalogMarkers();
    } else if(action==SoundAction::Download) {
      cancelSoundPreview();
      soundSettingsScreen.setError(!(localSoundNetworkEligible()&&otaService->requestSound(soundSettingsScreen.downloadId())));
    } else if(action==SoundAction::RefreshInstalled) {
      cancelSoundPreview();soundSelectionGrace.note(millis());ntfyClient.setPaused(true);refreshLocalSoundInstalled();
    }
    drawLocalSound();return;
  }
  if(handleAnniversaryPreviewTap(x,y))return;
  if (monthlySyncActive() || screenMode == ScreenMode::AnniversaryOpening) return;
  if (screenMode == ScreenMode::Home && anniversaryStateReady &&
      anniversaryState.invitationReady() && !(x >= 210 && y >= 155)) {
    drawAnniversaryInvitation();
    return;
  }

  if (screenMode == ScreenMode::AlarmSettings) {
    const AlarmSettingsScreen::Action action = alarmSettings.handleTap(x, y);
    if (action == AlarmSettingsScreen::Action::Settings) {
      screenMode = ScreenMode::Settings;
      setupPortal.menu(display, unicodeText, false, home::batteryPercentFromMv(rtcLink.batteryMv()));
    } else if (action == AlarmSettingsScreen::Action::Cancel) {
      showHome();
    } else if (action == AlarmSettingsScreen::Action::Save) {
      // Physical potentiometer remains the authoritative volume; a draft
      // opened before a knob movement must not overwrite it.
      alarmSettings.editConfig().volume = rtcLink.volumeKnown() ? lastVolume : alarmService.config().volume;
      if (alarmService.applyConfig(alarmSettings.editConfig())) {
        showHome();
      } else {
        alarmSettings.setSaveError(true);
        alarmSettings.draw();
        DIAG_PRINTLN("[ALARM] settings save failed");
      }
    } else {
      alarmSettings.startRepeatTracking(millis());
      alarmSettings.draw();
    }
    return;
  }

  if (screenMode == ScreenMode::MessagesList) {
    const MessagesListScreen::Action action =
        messagesListScreen.handleTap(x, y);
    if (action == MessagesListScreen::Action::Back) {
      showHome();
    } else if (action == MessagesListScreen::Action::OpenDetail) {
      showMessageDetail(messagesListScreen.selectedIndex());
    } else {
      messagesListScreen.draw();
    }
    return;
  }

  if (screenMode == ScreenMode::MessageDetail) {
    const MessageDetailScreen::Action action = messageDetail.handleTap(x, y);
    if (action == MessageDetailScreen::Action::Back) {
      showHome();
    }
    return;
  }

  if (screenMode == ScreenMode::AnniversaryInvitation) {
    if (x >= 260 && y <= 60) {
      showMessagesList();
    } else {
      screenMode = ScreenMode::AnniversaryOpening;
      clockui::button(display,22,187,276,43,clockui::rose);
      clockui::font(unicodeText,u8g2_font_helvB14_te,clockui::background,clockui::rose);
      clockui::center(unicodeText,160,215,"Odpiram...");
    }
    return;
  }
  if (screenMode == ScreenMode::AnniversaryGallery) {
    if (x >= 235 && y >= 195) {
      finishGallery();
    } else if (x >= 75 && x < 175 && y >= 195) {
      drawAnniversaryInvitation();
    } else {
      const bool previous = x < display.width() / 2;
      if (previous && anniversaryGalleryIndex > 0) --anniversaryGalleryIndex;
      if (!previous && anniversaryGalleryIndex + 1 < anniversaryState.revealCount()) {
        ++anniversaryGalleryIndex;
      }
      showAnniversaryGallery();
    }
    return;
  }
  if (screenMode == ScreenMode::AnniversarySync) return;

  if(handleMessagePopupTap(x,y))return;

  if (home::isHomeHeartTouch(x, y)) {
    brightness.blankScreen();
    DIAG_PRINTLN("[DISPLAY] blanked");
    return;
  }

  if (home::isSnoozeIndicatorTouch(
          x, y, alarmService.state() == alarmclock::AlarmState::Snoozed)) {
    alarmAudio.stop();
    if (alarmService.stop(clockTime.snapshot())) {
      showHome();
      DIAG_PRINTLN("[INPUT] snooze cancelled");
    }
    return;
  }

  if (x >= 260 && y <= 60) {
    Serial.printf(
        "[INPUT] touch x=%u y=%u duration_ms=%u action=messages\n",
        static_cast<unsigned>(x), static_cast<unsigned>(y), duration);
    showMessagesList();
    return;
  }
  if (x >= 210 && y >= 155) {
    Serial.printf(
        "[INPUT] touch x=%u y=%u duration_ms=%u action=alarm_settings\n",
        static_cast<unsigned>(x), static_cast<unsigned>(y), duration);
    alarmSettings.beginEdit(alarmService.config());
    alarmSettings.setHardwareAllowed(alarmService.hardwareAllowed());
    screenMode = ScreenMode::AlarmSettings;
    alarmSettings.draw();
    DIAG_PRINTF("[SCREEN] alarm_settings free_heap=%u\n", ESP.getFreeHeap());
    return;
  }
  if (photoStartResult != PhotoService::StartResult::kReady) {
    return;
  }

  const bool previous = x < display.width() / 2;
  Serial.printf("[INPUT] touch x=%u y=%u duration_ms=%u action=%s\n",
                static_cast<unsigned>(x), static_cast<unsigned>(y), duration,
                previous ? "previous" : "next");
  if (previous ? homeScreen.previousPhoto() : homeScreen.nextPhoto()) {
    markPhotoChanged();
  }
}

void handleTouch() {
  static uint32_t last = 0;
  const uint32_t now = micros();
  if (last) {
    const uint32_t gap = now - last;
    dispatchGap.record(gap);
    if (photoRenderedSinceDispatch) photoGap.record(gap);
    if (screenMode == ScreenMode::Ringing) ringingGap.record(gap);
    if (ntfyClient.streamState() == NtfyClient::StreamState::kConnecting)
      tlsGap.record(gap);
    if (immichSync && immichSync->processingActive()) immichGap.record(gap);
  }
  last = now;
  photoRenderedSinceDispatch = false;
  QueuedTouchTap tap;
  if (touchTapQueue == nullptr || xQueueReceive(touchTapQueue, &tap, 0) != pdPASS) {
    return;
  }
  const uint32_t maximumDuration =
      screenMode == ScreenMode::Home ? kMaximumTapMs : 2500;
  if (tap.durationMs > maximumDuration) {
    Serial.printf("[TOUCH] rejected reason=duration duration_ms=%lu\n",
                  static_cast<unsigned long>(tap.durationMs));
    return;
  }
  const uint32_t handlerAtMs = millis();
  const uint32_t queueWaitMs = handlerAtMs - tap.queuedAtMs;
  Serial.printf("[TOUCH] accepted capture_to_handler_ms=%lu queue_wait_ms=%lu\n",
                static_cast<unsigned long>(handlerAtMs - tap.capturedAtMs),
                static_cast<unsigned long>(queueWaitMs));
  handleTap(tap.x, tap.y, tap.durationMs);
#if defined(MATEJA_NTFY_ARCH_BENCHMARK)
  Serial.printf("{\"bench\":\"input_display\",\"source\":\"%s\",\"mode\":\"%s\",\"capture_ms\":%lu,\"handler_ms\":%lu,\"display_ms\":%lu,\"latency_ms\":%lu}\n",
    tap.capturedAtMs == ntfybench::injectedCaptureMs ? "injected":"physical",
    ntfybench::polling ? "B":"A", (unsigned long)tap.capturedAtMs,
    (unsigned long)handlerAtMs, (unsigned long)millis(),
    (unsigned long)(millis()-tap.capturedAtMs));
#endif
  Serial.printf("[TOUCH] display_complete capture_to_display_ms=%lu handler_ms=%lu\n",
                static_cast<unsigned long>(millis() - tap.capturedAtMs),
                static_cast<unsigned long>(millis() - handlerAtMs));
}

void drawVolumeOverlay() {
  if (brightness.screenBlanked()) {
    return;
  }
  const uint16_t bgColor =
      (screenMode == ScreenMode::Ringing) ? 0x0841 : kFallbackBackground;
  constexpr uint16_t kWarmWhite = 0xFF7B;
  constexpr uint16_t kCoral = 0xEBAC;

  // Home: upper-center photo region. Ringing: over the time region.
  const int16_t x = 80;
  const int16_t y = 55;
  const int16_t width = 160;
  const int16_t height = 38;

  constexpr int16_t w = width - 20, h = 30, barTop = 22;
  static GFXcanvas1 mask(w, h);
  if (!mask.getBuffer()) {
    volumeOverlayDirty = false;
    return;
  }
  volumeOverlayDrawMs = millis();
  static uint32_t homeRevision = 0;
  if (!volumeOverlayVisible ||
      (screenMode == ScreenMode::Home && homeRevision != homeScreen.renderRevision())) {
    display.fillRoundRect(x, y, width, height, 8, bgColor);
    display.drawRoundRect(x, y, width, height, 8, kCoral);
    homeRevision = homeScreen.renderRevision();
  }

  // Compose the changing area in one bit per pixel. Expand one row at a
  // time so the TFT never shows an erased label or an empty intermediate bar.
  mask.fillScreen(0);
  char label[8];
  home::formatVolumePercent(volumeOverlayPercent, label, sizeof(label));
  U8G2_FOR_ADAFRUIT_GFX text;
  text.begin(mask);
  text.setFont(u8g2_font_helvB14_te);
  text.setFontMode(1);
  text.setForegroundColor(1);
  text.drawUTF8(0, 15, label);
  mask.fillRoundRect(0, barTop, w, 6, 3, 1);
  const int16_t filled = w * volumeOverlayPercent / 100;
  uint16_t row[w];
  display.startWrite();
  display.setAddrWindow(x + 10, y + 2, w, h);
  for (int16_t j = 0; j < h; ++j) {
    for (int16_t i = 0; i < w; ++i) {
      const uint16_t ink = j < barTop ? kWarmWhite : (i < filled ? kCoral : 0x2104);
      row[i] = mask.getPixel(i, j) ? ink : bgColor;
    }
    display.writePixels(row, w);
  }
  display.endWrite();

  volumeOverlayVisible = true;
  volumeOverlayDirty = false;
}

void dismissVolumeOverlay() {
  if (!volumeOverlayVisible) {
    return;
  }
  volumeOverlayVisible = false;
  if (screenMode == ScreenMode::Home && home::allowHomeDraw(brightness.screenBlanked())) {
    homeScreen.refresh();
  } else if (screenMode == ScreenMode::Ringing) {
    const TimeService::Snapshot& now = clockTime.snapshot();
    ringingScreen.refreshCurrentTime(now.valid, now.hour, now.minute, true);
  }
}

// Reacts to the physical controls on the C3 coprocessor (pot, button, switch)
// as framed frames arrive over the RTC link. Volume applies live and persists
// only after stability; the switch toggles the hardware gate (never the stored
// config); the button snoozes a ringing alarm and otherwise dismisses to home.
void handlePhysicalInputs() {
  if (rtcLink.volumeKnown()) {
    const uint8_t volume = rtcLink.volumePercent();
    if (volume != lastVolume) {
      if(abs(int(volume)-int(lastVolume))>=2)batterySaver.activity(millis());
      lastVolume = volume;
      alarmAudio.setVolume(volume);
      if (screenMode == ScreenMode::AlarmSettings) alarmSettings.setLiveVolume(volume,!brightness.screenBlanked());
      volumeChangedAtMs = millis();
      volumePersistPending = true;
      DIAG_PRINTF("[INPUT] volume=%u\n", static_cast<unsigned>(volume));

      if (!brightness.screenBlanked() &&
          (screenMode == ScreenMode::Home || screenMode == ScreenMode::Ringing)) {
        volumeOverlayPercent = volume;
        volumeOverlayStartMs = millis();
        volumeOverlayDirty = true;
      }
    }
  }

  // Throttle only the visual update. Flush the last change even if the
  // potentiometer stops before the next 25 Hz refresh opportunity.
  if (brightness.screenBlanked() ||
      (screenMode != ScreenMode::Home && screenMode != ScreenMode::Ringing)) {
    volumeOverlayVisible = volumeOverlayDirty = false;
  } else if (volumeOverlayDirty &&
             (!volumeOverlayVisible || millis() - volumeOverlayDrawMs >= 40)) {
    drawVolumeOverlay();
  }

  if (rtcLink.alarmSwitchKnown()) {
    const std::uint32_t sequence = rtcLink.switchObservationSequence();
    if (sequence != lastProcessedSwitchSequence) {
      lastProcessedSwitchSequence = sequence;
      const bool on = rtcLink.alarmSwitchOn();
      const bool fromStatus = rtcLink.lastSwitchObservationFromStatus();
      const std::uint32_t observedAtMs =
          static_cast<std::uint32_t>(rtcLink.switchObservationAtMs());
      recordSwitchObservation(on, sequence, observedAtMs, fromStatus);

      if (alarmSwitchGuard.ringing()) {
        // A live Ringing episode: an OFF edge inside the short protection
        // window must be confirmed (several distinct observations) before it
        // may stop the alarm, so a transient contact glitch cannot silently
        // consume the occurrence.
        switchKnown = true;
        lastSwitchOn = on;
        handleSwitchDecision(alarmSwitchGuard.observe(sequence, on, millis()));
      } else if (!switchKnown || on != lastSwitchOn) {
        if(switchKnown)batterySaver.activity(millis());
        switchKnown = true;
        lastSwitchOn = on;
        if (!on) {
          // Stably-OFF outside Ringing: resolve any active occurrence while the
          // gate still allows stop(), then close the physical gate. Never touch
          // the stored config (time/days/enable).
          if (alarmService.state() == alarmclock::AlarmState::Ringing ||
              alarmService.state() == alarmclock::AlarmState::Snoozed) {
            stopAlarm(alarmaudit::StopSource::ConfirmedPhysicalSwitch);
          }
          alarmSwitchGuard.end();
          alarmService.setHardwareAllowed(false);
          DIAG_PRINTLN("[INPUT] switch=off alarms_blocked");
        } else {
          alarmService.setHardwareAllowed(true);
          DIAG_PRINTLN("[INPUT] switch=on alarms_allowed");
        }
        // Give the physical switch immediate visual feedback on the active screen.
        if (screenMode == ScreenMode::Home && home::allowHomeDraw(brightness.screenBlanked())) {
          homeScreen.refreshAlarm();
        } else if (screenMode == ScreenMode::AlarmSettings) {
          alarmSettings.setHardwareAllowed(alarmService.hardwareAllowed());
        }
      }
    }
  }

  const std::uint32_t snoozeCount = rtcLink.consumeSnoozePressed();
  for (std::uint32_t index = 0; index < snoozeCount; ++index) {
    batterySaver.activity(millis());
    if (screenMode == ScreenMode::Ringing) {
      snoozeAlarm(alarmaudit::SnoozeSource::PhysicalButton);
    } else if (setupPortal.active()) {
      setupPortal.cancel();
    } else {
      if(screenMode==ScreenMode::LocalUpload)PortalServices::cancelUploadBatch();
      if(screenMode==ScreenMode::OtaTransfer&&otaService&&!otaTransferSummary){otaService->cancelTransfer();continue;}
      showHome();
      DIAG_PRINTLN("[INPUT] button dismiss");
    }
  }
}

bool parseUnsigned(const char* value, unsigned long maximum,
                   unsigned long& parsed) {
  if (value == nullptr || value[0] == '\0') {
    return false;
  }
  errno = 0;
  char* end = nullptr;
  const unsigned long result = strtoul(value, &end, 10);
  if (errno != 0 || end == value || *end != '\0' || result > maximum) {
    return false;
  }
  parsed = result;
  return true;
}

void printCommands() {
  Serial.println(
      "[COMMANDS] !help !h !d !n !p !r !b 0..255 !v 0..100\n"
      "!setup start|stop|restart|status|credentials\n"
      "!alarm [on|off|set H M|days 7BITS|snooze-min N|test|snooze|stop]\n"
      "!msg [list|unread|read INDEX|ack] !ntfy [reconnect]\n"
      "!ota [status|check|update] !photos [status|sync|adopt-remote]\n"
      "!anniversary status !wifi [status|scan SSID] !rtc [sync] !c3 [ping]\n"
      "!localmem list | !localmem retry ID YES | !localmem delete ID YES | !localmem resume YES\n"
      "!storage status|restore-disabled|factory-reset !gift-reset !gift-reset-full\n"
      "!ls [DIR] !mkdir DIR !rmfile PATH !putfile PATH BYTES !wavraw BYTES");
#ifndef MATEJA_BETA_REVISION
  Serial.println("!t !x !e !q !Q !s !i !emoji !photo-swap-bench !alarm reset-day\n"
                 "!wifi off|on !audiofail on|off !ntfy tls-test legacy|fixed\n"
                 "!msg inject TEXT|processed ID|processed clear\n"
                 "!photos worker-delay|worker-busy|worker-test|worker-file|worker-cancel|"
                 "worker-stage|readonly-probe|worker-render|test-isolation");
#endif
}

#ifndef MATEJA_BETA_REVISION
bool writeSwapBenchFile(const char* path, const char* value) {
  File file = SD.open(path, FILE_WRITE);
  if (!file) return false;
  const std::size_t length = std::strlen(value);
  const bool ok = file.write(reinterpret_cast<const uint8_t*>(value), length) ==
                  length;
  file.close();
  return ok;
}

bool verifySwapBenchFile(const char* path, const char* expected) {
  File file = SD.open(path, FILE_READ);
  if (!file || file.size() != std::strlen(expected)) {
    if (file) file.close();
    return false;
  }
  char value[16] = {0};
  const std::size_t length = file.readBytes(value, sizeof(value) - 1);
  file.close();
  return length == std::strlen(expected) && std::strcmp(value, expected) == 0;
}

void cleanupSwapBench() {
  constexpr const char* files[] = {
      "/clock/.swap_bench_active/value", "/clock/.swap_bench_stage/value",
      "/clock/.swap_bench_previous/value"};
  constexpr const char* directories[] = {
      "/clock/.swap_bench_active", "/clock/.swap_bench_stage",
      "/clock/.swap_bench_previous"};
  for (const char* path : files) SD.remove(path);
  for (const char* path : directories) SD.rmdir(path);
}

void runPhotoSwapBench() {
  if (!sdIsMounted) {
    Serial.println("[PHOTO_SWAP_BENCH] FAIL reason=sd_unavailable");
    return;
  }
  cleanupSwapBench();
  const bool prepared = SD.mkdir("/clock/.swap_bench_active") &&
                        SD.mkdir("/clock/.swap_bench_stage") &&
                        writeSwapBenchFile("/clock/.swap_bench_active/value",
                                           "known-good") &&
                        writeSwapBenchFile("/clock/.swap_bench_stage/value",
                                           "replacement");
  const bool oldMoved = prepared &&
      SD.rename("/clock/.swap_bench_active", "/clock/.swap_bench_previous");
  const bool newMoved = oldMoved &&
      SD.rename("/clock/.swap_bench_stage", "/clock/.swap_bench_active");
  const bool verified = newMoved &&
      verifySwapBenchFile("/clock/.swap_bench_previous/value", "known-good") &&
      verifySwapBenchFile("/clock/.swap_bench_active/value", "replacement");
  cleanupSwapBench();
  const bool cleaned = !SD.exists("/clock/.swap_bench_active") &&
                       !SD.exists("/clock/.swap_bench_stage") &&
                       !SD.exists("/clock/.swap_bench_previous");
  Serial.printf(
      "[PHOTO_SWAP_BENCH] %s prepared=%s old_moved=%s new_moved=%s "
      "verified=%s cleaned=%s\n",
      prepared && oldMoved && newMoved && verified && cleaned ? "PASS" : "FAIL",
      prepared ? "yes" : "no", oldMoved ? "yes" : "no",
      newMoved ? "yes" : "no", verified ? "yes" : "no",
      cleaned ? "yes" : "no");
}

#endif
int minutesUntilNextScheduledAlarm() {
  const TimeService::Snapshot& now = clockTime.snapshot();
  static alarmclock::MaintenanceAlarmGuard guard;
  const alarmclock::ClockSample sample(now.valid,now.epochSeconds,now.year,
      now.yearDay,now.weekday,now.month+1,now.day,now.hour,now.minute);
  return guard.minutesUntil(sample,alarmService.config(),
                            alarmService.hardwareAllowed(),alarmService.handledOccurrence());
}

void refreshHomeIfVisible() {
  if (screenMode == ScreenMode::Home && home::allowHomeDraw(brightness.screenBlanked())) {
    homeScreen.refresh();
  }
}

void drainSerial() {
  while (Serial.available() > 0) {
    Serial.read();
  }
  delay(50);
  while (Serial.available() > 0) {
    Serial.read();
  }
}

void drawWavStatus() {
  display.fillScreen(kFallbackBackground);
  unicodeText.setFont(u8g2_font_9x15_te);
  unicodeText.setFontMode(1);
  unicodeText.setForegroundColor(kWarmWhite);
  constexpr char title[] = "Prenašam zvok budilke";
  const int16_t titleWidth = unicodeText.getUTF8Width(title);
  unicodeText.drawUTF8((display.width() - titleWidth) / 2, 100, title);
  unicodeText.setFont(u8g2_font_6x12_te);
  unicodeText.setFontMode(1);
  unicodeText.setForegroundColor(0xAD55);
  constexpr char hint[] = "Ne odklapljaj USB";
  const int16_t hintWidth = unicodeText.getUTF8Width(hint);
  unicodeText.drawUTF8((display.width() - hintWidth) / 2, 130, hint);
}

void printSdInfo() {
  const uint64_t total = SD.totalBytes();
  const uint64_t used = SD.usedBytes();
  DIAG_PRINTF("[SD_INFO] total=%llu used=%llu free=%llu audio_dir=%u "
                "audio_file=%u\n", total, used, total - used,
                static_cast<unsigned>(SD.exists("/clock/audio")),
                static_cast<unsigned>(SD.exists(kWavPath)));
}

void printWavResult(WavUploader::Result result) {
  switch (result) {
    case WavUploader::Result::kSuccess:
      Serial.printf("[WAV_UPLOAD] done path=%s\n", kWavPath);
      break;
    case WavUploader::Result::kCrcError:
      Serial.printf("[WAV_UPLOAD] fail reason=crc path=%s\n", kWavPath);
      break;
    case WavUploader::Result::kSdError:
      Serial.printf("[WAV_UPLOAD] fail reason=sd path=%s\n", kWavPath);
      break;
    case WavUploader::Result::kTimeout:
      Serial.printf("[WAV_UPLOAD] fail reason=timeout path=%s\n", kWavPath);
      break;
    case WavUploader::Result::kSizeError:
      Serial.printf("[WAV_UPLOAD] fail reason=size path=%s\n", kWavPath);
      break;
    case WavUploader::Result::kFinalizeError:
      Serial.printf("[WAV_UPLOAD] fail reason=finalize path=%s\n", kWavPath);
      break;
  }
}

namespace {

struct FullResetCounts {
  unsigned long removed = 0;
  unsigned long photosKept = 0;
  unsigned long manifestKept = 0;
};

// Recursively delete every entry under 'directory' except fullreset-protected
// paths. Returns true when protected content remains in the directory, so the
// caller must not remove the directory itself.
//
// Deleting entries while a FAT directory iterator is active can skip adjacent
// entries; survivors are swept by bounded follow-up passes.
bool wipeSdDirectory(const char* directory, FullResetCounts& counts,
                     int pass = 0) {
  File handle = SD.open(directory, FILE_READ);
  if (!handle || !handle.isDirectory()) {
    if (handle) handle.close();
    return false;
  }
  bool hasProtected = false;
  bool removedAnyThisPass = false;
  unsigned long yieldCounter = 0;
  for (File entry = handle.openNextFile(); entry;
       entry = handle.openNextFile()) {
    // The delete sweep can run for many seconds; yield periodically so the
    // task watchdog of the loop() task does not reset the board mid-wipe.
    if ((++yieldCounter & 0x3F) == 0) {
      delay(1);
    }
    char path[128];
    const char* name = entry.name();
    if (name[0] == '/') {
      std::snprintf(path, sizeof(path), "%s", name);
    } else if (std::strcmp(directory, "/") == 0) {
      std::snprintf(path, sizeof(path), "/%s", name);
    } else {
      std::snprintf(path, sizeof(path), "%s/%s", directory, name);
    }
    if (fullreset::isProtectedPath(path)) {
      hasProtected = true;
      if (fullreset::isPhotoPath(path)) ++counts.photosKept;
      if (fullreset::isManifestPath(path)) ++counts.manifestKept;
      entry.close();
      continue;
    }
    if (entry.isDirectory()) {
      const bool childProtected = wipeSdDirectory(path, counts);
      entry.close();
      if (childProtected) {
        hasProtected = true;
      } else if (SD.rmdir(path)) {
        ++counts.removed;
        removedAnyThisPass = true;
      } else {
        hasProtected = true;
      }
      continue;
    }
    if (SD.remove(path)) {
      ++counts.removed;
      removedAnyThisPass = true;
    }
    entry.close();
  }
  handle.close();
  if (removedAnyThisPass && pass < 5) {
    return wipeSdDirectory(directory, counts, pass + 1) || hasProtected;
  }
  return hasProtected;
}

}  // namespace

void executeAlarmCommand(const char* command) {
  const alarmclock::AlarmSerialCommand parsed =
      alarmclock::parseAlarmSerialCommand(command);
  alarmclock::AlarmConfig next = alarmService.config();
  bool saved = true;
  switch (parsed.type) {
    case alarmclock::AlarmSerialCommandType::Status: {
#ifdef MATEJA_BETA_REVISION
      // The full audit exceeds the DAC buffer duration at 115200 baud.
      if (alarmService.state() == alarmclock::AlarmState::Ringing) {
        Serial.println("[ALARM_STATUS] state=ringing audit=deferred");
        return;
      }
      if(alarmAudio.previewActive()){
        Serial.println("[ALARM_STATUS] state=preview audit=deferred");
        return;
      }
#endif
      alarmService.printStatus();
      alarmAudio.printStatus();
      char audit[alarmaudit::kMaxRecordBytes];
      if (alarmaudit::serialize(alarmAuditRecord, audit, sizeof(audit))) {
        Serial.printf("[ALARM_AUDIT] %s\n", audit);
      }
      return;
    }
    case alarmclock::AlarmSerialCommandType::Enable:
      saved = alarmService.setEnabled(true);
      break;
    case alarmclock::AlarmSerialCommandType::Disable:
      if (alarmService.state() == alarmclock::AlarmState::Ringing ||
          alarmService.state() == alarmclock::AlarmState::Snoozed) {
        stopAlarm(alarmaudit::StopSource::Serial);
        showHome();
      } else {
        alarmAudio.stop();
        alarmSwitchGuard.end();
        if (screenMode == ScreenMode::Ringing) {
          showHome();
        }
      }
      saved = alarmService.setEnabled(false);
      break;
    case alarmclock::AlarmSerialCommandType::SetTime:
      next.hour = parsed.hour;
      next.minute = parsed.minute;
      saved = alarmService.applyConfig(next);
      break;
    case alarmclock::AlarmSerialCommandType::SetDays:
      saved = alarmService.setDays(parsed.daysMask);
      break;
    case alarmclock::AlarmSerialCommandType::SetSnoozeMinutes:
      saved = alarmService.setSnoozeMinutes(parsed.snoozeMinutes);
      break;
    case alarmclock::AlarmSerialCommandType::Test:
      if (!alarmService.hardwareAllowed() ||
          alarmService.state() != alarmclock::AlarmState::Armed) {
        DIAG_PRINTLN("[ALARM] test rejected: hardware gate closed or alarm active");
        return;
      }
      alarmService.testRing(clockTime.snapshot());
      showRinging();
      return;
    case alarmclock::AlarmSerialCommandType::Snooze:
      if (!snoozeAlarm(alarmaudit::SnoozeSource::Serial)) {
        DIAG_PRINTLN("[ALARM] snooze rejected");
      }
      return;
    case alarmclock::AlarmSerialCommandType::Stop:
      if (stopAlarm(alarmaudit::StopSource::Serial)) {
        showHome();
      } else {
        DIAG_PRINTLN("[ALARM] stop rejected");
      }
      return;
    case alarmclock::AlarmSerialCommandType::ResetHandledDay:
#ifndef MATEJA_BETA_REVISION
      if (alarmService.resetHandledDay()) {
        alarmService.printStatus();
      } else {
        DIAG_PRINTLN("[ALARM] settings save failed");
      }
      return;
#endif
    case alarmclock::AlarmSerialCommandType::Invalid:
      Serial.println("[ALARM] invalid command");
      return;
  }
  if (!saved) {
    DIAG_PRINTLN("[ALARM] settings save failed");
    refreshHomeIfVisible();
    return;
  }
  refreshHomeIfVisible();
  alarmService.printStatus();
}

void executeCommand(const char* command) {
#ifdef MATEJA_UI_ACCEPTANCE
  // Wired lab only: inject the exact normal touch dispatcher and report
  // nonprivate state. Never compiled into the production firmware.
  if(!strncmp(command,"uiaccept ",9)){
    // RAM-only schedule and exact touch testing are reserved for this wired
    // lab build. Never modify a real alarm occurrence or user schedule.
    const char* op=command+9;
    if(!strcmp(op,"schedule-next")){
      const auto now=clockTime.snapshot();
      if(uiRamScheduled || !now.valid || !alarmService.hardwareAllowed() ||
         alarmService.state()!=alarmclock::AlarmState::Armed || alarmAudio.isPlaying() ||
         setupPortal.active() || minutesUntilNextScheduledAlarm()<=kOtaAlarmSafetyMinutes){
        Serial.println("[UI_ACCEPT] schedule rejected");return;
      }
      const time_t due=now.epochSeconds-now.epochSeconds%60+60;
      struct tm local{};localtime_r(&due,&local);
      auto next=alarmService.config();
      next.softwareEnabled=true;next.daysMask=127;next.hour=local.tm_hour;
      next.minute=local.tm_min;next.snoozeMinutes=1;
      uiRamScheduled=alarmService.setRamTestSchedule(next);
      Serial.printf("[UI_ACCEPT] ram_schedule=%u due=%lld local=%02d:%02d\n",
                    unsigned(uiRamScheduled),static_cast<long long>(due),local.tm_hour,local.tm_min);
    }else if(!strcmp(op,"status")){
      Serial.printf("[UI_ACCEPT] mode=%u blank=%u preview=%u pending=%u failed=%u selected=%s\n",
        unsigned(screenMode),unsigned(brightness.screenBlanked()),unsigned(alarmAudio.previewActive()),
        unsigned(soundPreviewRequest.pending()),unsigned(soundPreviewFailed()),
        alarmAudio.selectedSound()[0]?alarmAudio.selectedSound():"default");
    }else if(!strcmp(op,"cancel-preview")){
      cancelSoundPreview();Serial.println("[UI_ACCEPT] preview cancelled");
    }else {
      unsigned x,y;char tail;
      if(sscanf(op,"tap %u %u %c",&x,&y,&tail)==2 && x<320 && y<240){
        const bool portalCancel=setupPortal.active() && screenMode==ScreenMode::PhoneSetup &&
                                x>=175 && y>=184;
        if(setupPortal.active() && !portalCancel){Serial.println("[UI_ACCEPT] rejected");return;}
        const auto state=alarmService.state();
        const bool audition=alarmService.origin()==alarmclock::AlarmOrigin::Test ||
                            (uiRamScheduled && alarmService.origin()==alarmclock::AlarmOrigin::Scheduled);
        const bool testControl=audition && ((state==alarmclock::AlarmState::Ringing &&
          (RingingScreen::stopTarget().contains(x,y)||RingingScreen::snoozeTarget().contains(x,y))) ||
          (state==alarmclock::AlarmState::Snoozed && home::isSnoozeIndicatorTouch(x,y,true)));
        if(!testControl && !portalCancel && (state!=alarmclock::AlarmState::Armed || uiRamScheduled ||
             minutesUntilNextScheduledAlarm()<=kOtaAlarmSafetyMinutes)){
          Serial.println("[UI_ACCEPT] rejected");return;
        }
        handleTap(x,y,30);
        Serial.printf("[UI_ACCEPT] tap=%u,%u mode=%u blank=%u\n",x,y,unsigned(screenMode),unsigned(brightness.screenBlanked()));
      }else Serial.println("[UI_ACCEPT] rejected");
    }
    return;
  }
#endif

#ifdef MATEJA_QUIET_HOME_TEST
  if(!strncmp(command,"quiettest ",10)){
    if(alarmService.state()!=alarmclock::AlarmState::Armed || alarmAudio.isPlaying() ||
      screenMode!=ScreenMode::Home || monthlySyncActive()){
      Serial.println("[QUIET_TEST] rejected");return;
    }
    const char* op=command+10;
    if(!strcmp(op,"blank")) brightness.blankScreen();
    else if(!strcmp(op,"due")) lastPhotoChangeAt=millis()-kSlideshowIntervalMs;
    else if(!strcmp(op,"wake")) handleTap(100,100,30);
    else if(strcmp(op,"status")) {Serial.println("[QUIET_TEST] invalid");return;}
    Serial.printf("[QUIET_TEST] op=%s blank=%u photo=%u last=%lu now=%lu revision=%lu\n",op,
      unsigned(brightness.screenBlanked()),unsigned(photos.currentNumber()),
      (unsigned long)lastPhotoChangeAt,(unsigned long)millis(),(unsigned long)homeScreen.renderRevision());
    return;
  }
#endif

  if (alarmService.state() == alarmclock::AlarmState::Ringing &&
      std::strcmp(command, "alarm") != 0 &&
      std::strcmp(command, "alarm stop") != 0 &&
      std::strcmp(command, "alarm snooze") != 0) {
    DIAG_PRINTLN("[ALARM] administrative command unavailable while ringing");
    return;
  }
#ifdef MATEJA_BATTERY_DIAGNOSTIC
  if(!strncmp(command,"battery-test ",13)){
    const char* op=command+13;unsigned long value=0;
    if(strcmp(op,"status")&& (setupPortal.active()||alarmService.state()!=alarmclock::AlarmState::Armed||alarmAudio.isPlaying()||PortalServices::uploadBatchProgress().active||(otaService&&otaService->needsNetworkExclusivity()))){Serial.println("[BATTERY_TEST] rejected while busy");return;}
    if(!strcmp(op,"clear")){batterySimulated=false;batterySaver.resetMeasurement(millis());}
    else if(!strcmp(op,"idle")&&batterySimulated){batterySaver.activity(millis()-powersaver::kIdleMs);}
    else if(!strncmp(op,"percent ",8)&&parseUnsigned(op+8,100,value)){
      uint16_t mv=3300;while(mv<4200&&home::batteryPercentFromMv(mv)<int(value))++mv;
      batterySimulated=true;batterySimMv=mv;batterySaver.resetMeasurement(millis());
    }else if(!strncmp(op,"mv ",3)&&parseUnsigned(op+3,4300,value)&&(value==0||value>=2500)){
      batterySimulated=true;batterySimMv=uint16_t(value);
      // Preserve trend across successive simulated observations; explicit
      // percent selection above instead starts an independent test.
    }else if(strcmp(op,"status")){Serial.println("[BATTERY_TEST] use percent 0..100 | mv 2500..4300 or 0 invalid | idle | clear | status");return;}
    Serial.printf("[BATTERY_TEST] enabled=%u mv=%u percent=%d mode=%u likely=%u configured=%u effective=%u blank=%u autoBlank=%u ntfyWindow=%u ntfyPaused=%u catchupAnchor=%u backgroundAllowed=%u\n",unsigned(batterySimulated),unsigned(batterySimMv),batterySaver.percent(),unsigned(batterySaver.mode()),unsigned(batterySaver.likelyCharging()),unsigned(brightness.value()),unsigned(brightness.effectiveValue()),unsigned(brightness.screenBlanked()),unsigned(brightness.batteryBlanked()),unsigned(batterySaver.ntfyWindowOpen()),unsigned(ntfyClient.paused()),unsigned(ntfyClient.hasCatchupAnchor()),unsigned(batterySaver.backgroundMayStart(millis())));
    return;
  }
#endif
  if (!strcmp(command, "help") || !strcmp(command, "h") || !strcmp(command, "H")) {
    printCommands();
    return;
  }
  if (!strcmp(command, "setup status")) {
    setupPortal.printStatus();
    return;
  }
  if (!strcmp(command, "setup credentials")) {
    setupPortal.printCredentials();
    return;
  }
  if (!strcmp(command, "setup stop")) {
    if (setupPortal.active()) setupPortal.cancel();
    setupPortal.printStatus();
    return;
  }
  if (!strcmp(command, "setup start") || !strcmp(command, "setup restart")) {
    if (!requestSetup(!strcmp(command, "setup restart"))) Serial.println("[SETUP] busy");
    else setupPortal.printStatus();
    return;
  }
  if (setupPortal.active() && strcmp(command, "d") && strcmp(command, "alarm") &&
      strcmp(command, "alarm test") && strcmp(command, "photos status") &&
      strcmp(command, "ntfy") && strcmp(command, "wifi status")) {
    Serial.println("[SETUP] busy");
    return;
  }
  if (command[0] == '\0') {
    return;
  }
  if (!strcmp(command,"storage restore-disabled") ||
      !strcmp(command,"storage factory-reset")) {
    if (alarmService.state()!=alarmclock::AlarmState::Armed || alarmAudio.isPlaying()) return;
    bool ok = !strcmp(command,"storage factory-reset") ? storage::factoryReset()
                                                       : sdIsMounted && storage::restore();
    Serial.printf("[STORE] maintenance=%s\n",ok ? "ok" : "failed");
    if (ok) { Serial.flush(); ESP.restart(); }
    return;
  }
  if (!strcmp(command,"storage status")) {
    Serial.printf("[STORE] alarm=%s wifi=%s\n", storage::healthy()?"valid":"unavailable",
                  clockTime.profiles().count?"configured":"offline");
    return;
  }
#if defined(MATEJA_GRACE_DIAGNOSTIC)
  if (std::strncmp(command, "grace ", 6) == 0) {
    const char* action = command + 6;
    if (std::strcmp(action, "reboot") == 0) {
      Serial.println("[GRACE_DIAG] restart without alarm dismissal");
      Serial.flush();
      ESP.restart();
      return;
    }
    if (std::strcmp(action, "real") == 0) {
      graceRealClock = true;
      Serial.println("[GRACE_DIAG] real clock");
      return;
    }
    unsigned long epoch = 0;
    if (std::strncmp(action, "epoch ", 6) == 0 &&
        parseUnsigned(action + 6, 2147483647UL, epoch) &&
        (epoch == 0 || epoch >= 1700000000UL)) {
      graceRealClock = false;
      graceClock = TimeService::Snapshot{};
      if (epoch != 0) {
        const time_t instant = static_cast<time_t>(epoch);
        std::tm local{};
        localtime_r(&instant, &local);
        graceClock.valid = true;
        graceClock.epochSeconds = instant;
        graceClock.year = local.tm_year + 1900;
        graceClock.yearDay = local.tm_yday;
        graceClock.hour = local.tm_hour;
        graceClock.minute = local.tm_min;
        graceClock.day = local.tm_mday;
        graceClock.weekday = local.tm_wday;
        graceClock.month = local.tm_mon;
      }
      rtcTestSchedule = true;  // Also cap a ring from a reloaded SD fixture.
      Serial.printf("[GRACE_DIAG] injected_epoch=%lu\n", epoch);
      return;
    }
    if (alarmService.state() != alarmclock::AlarmState::Armed) return;
    if (std::strcmp(action, "ota-stage-boot") == 0) {
      const auto* running = esp_ota_get_running_partition();
      const auto* target = esp_ota_get_next_update_partition(nullptr);
      if (graceRealClock || graceClock.valid || alarmService.config().softwareEnabled ||
          running == nullptr || running->subtype != ESP_PARTITION_SUBTYPE_APP_OTA_0 ||
          target == nullptr || target->subtype != ESP_PARTITION_SUBTYPE_APP_OTA_1 ||
          esp_ota_set_boot_partition(target) != ESP_OK) {
        Serial.println("[GRACE_DIAG] staged OTA boot rejected");
        return;
      }
      Serial.println("[GRACE_DIAG] staged OTA1 selected");
      Serial.flush();
      ESP.restart();
      return;
    }
    if (std::strcmp(action, "ota-fail-health") == 0) {
      const auto* running = esp_ota_get_running_partition();
      esp_ota_img_states_t state;
      if (otaService != nullptr && running != nullptr &&
          running->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_1 &&
          esp_ota_get_state_partition(running, &state) == ESP_OK &&
          state == ESP_OTA_IMG_PENDING_VERIFY) {
        otaService->markSetupHealthy(false);
        Serial.println("[GRACE_DIAG] OTA1 fixture health failed");
      }
      return;
    }
    if (storage::diagnostic(action)) return;
    const bool durable = std::strncmp(action, "durable ", 8) == 0;
    const bool ram = std::strncmp(action, "ram ", 4) == 0;
    unsigned hour = 0, minute = 0, volume = 0, seconds = 0;
    char trailing;
    if ((durable || ram) &&
        std::sscanf(action + (durable ? 8 : 4), "%u %u %u %u %c",
                    &hour, &minute, &volume, &seconds, &trailing) == 4 &&
        hour < 24 && minute < 60 && volume <= 35 && seconds >= 1 && seconds <= 49) {
      const alarmclock::AlarmConfig config(true, hour, minute, 127, 1, volume);
      const bool accepted = durable ? alarmService.applyConfig(config)
                                    : alarmService.setRamTestSchedule(config);
      if (accepted) {
        rtcTestRingLimitMs = seconds * 1000;
        rtcTestSchedule = true;
      }
      Serial.printf("[GRACE_DIAG] schedule=%s durable=%u\n",
                    accepted ? "ok" : "rejected", unsigned(durable));
      return;
    }
    Serial.println("[GRACE_DIAG] invalid command");
    return;
  }
#endif
#if defined(MATEJA_TINY_PCM_WAV) && defined(MATEJA_NTFY_OWNER_DIAGNOSTIC)
  const bool missingFixture = std::strncmp(command, "tiny missing ", 13) == 0;
  if (missingFixture || std::strncmp(command, "tiny ring ", 10) == 0) {
    unsigned volume = 0;
    unsigned seconds = 0;
    char trailing;
    if (std::sscanf(command + (missingFixture ? 13 : 10), "%u %u %c",
                    &volume, &seconds, &trailing) != 2 ||
        volume > 100 || seconds < 1 || seconds > 60 ||
        alarmService.state() != alarmclock::AlarmState::Armed) {
      Serial.println("[TINY_DIAG] ring rejected");
      return;
    }
    tinyTestVolume = static_cast<int>(volume);
    tinyTestLimitMs = seconds * 1000;
    alarmService.testRing(clockTime.snapshot());
    if (alarmService.state() != alarmclock::AlarmState::Ringing) {
      tinyTestVolume = -1;
      Serial.println("[TINY_DIAG] ring blocked by physical switch");
      return;
    }
    alarmAudio.setDiagnosticWavPath(
        missingFixture ? "/clock/tiny-diag-intentionally-absent.wav" : nullptr);
    showRinging();
    return;
  }
#endif
  if (strncmp(command, "wifi", 4) == 0 &&
      (command[4] == '\0' || command[4] == ' ')) {
    const char* action = command + 4;
    while (*action == ' ') ++action;
    if (*action == '\0' || std::strcmp(action, "status") == 0) {
      const bool connected = WiFi.status() == WL_CONNECTED;
      Serial.printf("[WIFI_STATUS] connected=%s status=%u rssi=%d ip=%s\n",
                    connected ? "yes" : "no",
                    static_cast<unsigned>(WiFi.status()),
                    connected ? WiFi.RSSI() : 0,
                    connected ? WiFi.localIP().toString().c_str() : "none");
      return;
    }
    if (strncmp(action, "scan ", 5) == 0 && action[5] != '\0') {
      const char* target = action + 5;
      const int count = WiFi.scanNetworks(false, true);
      bool found = false;
      int bestRssi = -127;
      int channel = 0;
      int auth = 0;
      for (int index = 0; index < count; ++index) {
        if (WiFi.SSID(index) == target && WiFi.RSSI(index) > bestRssi) {
          found = true;
          bestRssi = WiFi.RSSI(index);
          channel = WiFi.channel(index);
          auth = static_cast<int>(WiFi.encryptionType(index));
        }
      }
      WiFi.scanDelete();
      Serial.printf("[WIFI_SCAN] target_len=%u visible=%s rssi=%d channel=%d auth=%d\n",
                    static_cast<unsigned>(std::strlen(target)),
                    found ? "yes" : "no", found ? bestRssi : 0,
                    found ? channel : 0, found ? auth : -1);
      return;
    }
#ifndef MATEJA_BETA_REVISION
    if (std::strcmp(action, "off") == 0) {
      clockTime.setRadioOff(true);
      return;
    }
    if (std::strcmp(action, "on") == 0) {
      clockTime.setRadioOff(false);
      return;
    }
    Serial.println("[WIFI] usage: !wifi status|scan SSID|off|on (off/on dev-only)");
#endif
    return;
  }
#ifndef MATEJA_BETA_REVISION
  if (std::strcmp(command, "photo-swap-bench") == 0) {
    runPhotoSwapBench();
    return;
  }
#endif
  if (strncmp(command, "anniversary", 11) == 0 &&
      (command[11] == '\0' || command[11] == ' ')) {
    const char* action = command[11] == ' ' ? command + 12 : "status";
    if (std::strcmp(action, "status") == 0) {
      const TimeService::Snapshot& snapshot = clockTime.snapshot();
      const anniversary::Date local = anniversary::fromLocalSnapshot(
          snapshot.valid, snapshot.year, snapshot.month, snapshot.day,
          snapshot.hour, snapshot.minute);
      Serial.printf(
          "[ANNIVERSARY_STATUS] ready=%s relationship=%04d-%02d-%02d "
          "local=%04d-%02d-%02d valid=%s month_key=%d state=%u "
          "baseline=%u reveal=%u viewed=%s due=%s poll=%s\n",
          anniversaryStateReady ? "yes" : "no",
          anniversaryState.relationshipDate().year,
          anniversaryState.relationshipDate().month,
          anniversaryState.relationshipDate().day, local.year, local.month,
          local.day, local.valid ? "yes" : "no", anniversaryState.monthKey(),
          static_cast<unsigned>(anniversaryState.status()),
          anniversaryState.baselineCount(), anniversaryState.revealCount(),
          anniversaryState.viewed() ? "yes" : "no",
          anniversary::anniversaryDue(anniversaryState.relationshipDate(), local,
                                      anniversaryState.monthKey())
              ? "yes" : "no",
          screenMode == ScreenMode::AnniversaryInvitation &&
                  !brightness.screenBlanked() && !anniversaryState.viewed()
              ? "eligible" : "stopped");
      return;
    }
#if defined(MATEJA_WORKER_DIAGNOSTIC_MODE)
    if (std::strcmp(action, "simulate-nov11") == 0) {
      const anniversary::Date simulated = anniversary::fromLocalSnapshot(
          true, 2026, 10, 11, 12, 0);
      Serial.printf(
          "[ANNIVERSARY_SIM] date=%04d-%02d-%02d months=%d due=%s "
          "production_state_written=no rtc_written=no alarm_written=no\n",
          simulated.year, simulated.month, simulated.day,
          anniversary::completedCalendarMonths(
              anniversaryState.relationshipDate(), simulated),
          anniversary::anniversaryDue(anniversaryState.relationshipDate(),
                                      simulated, 0)
              ? "yes" : "no");
      display.fillScreen(0x1082);
      unicodeText.setForegroundColor(kWarmWhite);
      unicodeText.setBackgroundColor(0x1082);
      unicodeText.setFont(u8g2_font_helvB14_tf);
      unicodeText.setCursor(82, 48);
      unicodeText.print("11. NOVEMBER");
      unicodeText.setCursor(67, 94);
      unicodeText.print("7 mesecev skupaj");
      unicodeText.setFont(u8g2_font_helvR12_tf);
      unicodeText.setCursor(54, 144);
      unicodeText.print("Diagnostični prikaz");
      unicodeText.setCursor(50, 202);
      unicodeText.print("Brez spremembe stanja");
      return;
    }
#endif
    Serial.println("[ANNIVERSARY] usage: !anniversary status");
    return;
  }
#if defined(MATEJA_WORKER_DIAGNOSTIC_MODE)
  if (strncmp(command, "photo-export ", 13) == 0) {
    unsigned long number = 0;
    if (!parseUnsigned(command + 13, 9999, number) || number == 0 ||
        !sdIsMounted) {
      Serial.println("[PHOTO_EXPORT] rejected");
      return;
    }
    char path[64];
    std::snprintf(path, sizeof(path), "/clock/photos/photo_%04lu.jpg", number);
    SdArbiter::Guard sd(25);
    File file = sd ? SD.open(path, FILE_READ) : File();
    if (!file) {
      Serial.printf("[PHOTO_EXPORT] missing path=%s\n", path);
      return;
    }
    Serial.printf("[PHOTO_EXPORT_BEGIN] number=%lu bytes=%lu\n", number,
                  static_cast<unsigned long>(file.size()));
    static const char digits[] = "0123456789abcdef";
    uint8_t bytes[48];
    char hex[sizeof(bytes) * 2 + 1];
    while (file.available()) {
      const size_t amount = file.read(bytes, sizeof(bytes));
      for (size_t i = 0; i < amount; ++i) {
        hex[i * 2] = digits[bytes[i] >> 4];
        hex[i * 2 + 1] = digits[bytes[i] & 0x0F];
      }
      hex[amount * 2] = '\0';
      Serial.println(hex);
      delay(1);
    }
    file.close();
    Serial.printf("[PHOTO_EXPORT_END] number=%lu\n", number);
    return;
  }
#endif
  if (command[1] == '\0') {
    switch (command[0]) {
      case 'n':
      case 'N':
        if (photoStartResult == PhotoService::StartResult::kReady &&
            homeScreen.nextPhoto()) {
          markPhotoChanged();
        }
        return;
      case 'p':
      case 'P':
        if (photoStartResult == PhotoService::StartResult::kReady &&
            homeScreen.previousPhoto()) {
          markPhotoChanged();
        }
        return;
      case 'r':
      case 'R':
        if (photoStartResult == PhotoService::StartResult::kReady &&
            homeScreen.randomPhoto()) {
          markPhotoChanged();
        }
        return;
#ifndef MATEJA_BETA_REVISION
      case 't':
      case 'T':
        if (photoStartResult != PhotoService::StartResult::kReady) {
          homeScreen.showInitial();
          return;
        }
        Serial.println("[HOME_TEST] starting 10 sequential Home renders");
        for (uint8_t i = 0; i < 10; ++i) {
          if (!homeScreen.nextPhoto()) {
            break;
          }
          delay(20);
        }
        markPhotoChanged();
        photos.printStats();
        Serial.println("[HOME_TEST] complete");
        return;
      case 'x':
      case 'X':
        if (photoStartResult == PhotoService::StartResult::kReady) {
          photos.runFailureSelfTest();
          homeScreen.refresh();
          photos.printStats();
        }
        return;
      case 'e':
      case 'E':
        homeScreen.showLibraryError();
        Serial.println("[HOME_TEST] library error screen displayed");
        return;
#endif
      case 'd':
      case 'D':
        Serial.printf("[UI] uptime_ms=%lu samples=%u sample_max_us=%u loop_stack=%u touch_stack=%u\n",
                      millis(), sampleCount.load(), samplePeakUs.load(),
                      unsigned(uxTaskGetStackHighWaterMark(nullptr)),
                      touchTaskHandle ? unsigned(uxTaskGetStackHighWaterMark(touchTaskHandle)) : 0U);
        dispatchGap.print("dispatch");
        schedulerGap.print("scheduler");
        photoGap.print("photo");
        tlsGap.print("tls");
        immichGap.print("immich");
        ringingGap.print("ring");
        photos.printStats();
        printSdInfo();
        clockTime.printStatus();
        brightness.printStatus();
        alarmService.printStatus();
        alarmAudio.printStatus();
        DIAG_PRINTF("[SCREEN] mode=%u free_heap=%u\n",
                      static_cast<unsigned>(screenMode), ESP.getFreeHeap());
        return;
#ifndef MATEJA_BETA_REVISION
      case 'q':
        runAudioDiagnostic();
        return;
      case 'Q':
        runFocusedAudioTest();
        return;
      case 's':
      case 'S':
        runFrequencySweep();
        return;
      case 'i':
      case 'I':
        inspectAudioFiles();
        return;
#endif
      default:
        return;
    }
  }

  if (strncmp(command, "msg", 3) == 0 &&
      (command[3] == '\0' || command[3] == ' ')) {
    if (command[3] == '\0') {
      messageService.printStatus();
      ntfyClient.printStatus();
      return;
    }
    if (strncmp(command + 4, "list", 4) == 0 &&
        (command[8] == '\0' || command[8] == ' ')) {
      messageService.printList();
      return;
    }
    if (strncmp(command + 4, "unread", 6) == 0 &&
        (command[10] == '\0' || command[10] == ' ')) {
      const MessageStatus status = messageService.status();
      Serial.printf("[MSGRO] unread=%u count=%u\n",
                    static_cast<unsigned>(status.unreadCount),
                    static_cast<unsigned>(messageService.count()));
      return;
    }
    if (strncmp(command + 4, "ack", 3) == 0 &&
        (command[7] == '\0' || command[7] == ' ')) {
      ntfyClient.requestAck();
      Serial.println("[MSGRO] ack queued");
      return;
    }
    if (strncmp(command + 4, "read", 4) == 0 && command[8] == ' ') {
      unsigned long index = 0;
      if (parseUnsigned(command + 9, 100, index) &&
          messageService.markReadAtIndex(index)) {
        ntfyClient.requestAck();
        Serial.printf("[MSGRO] marked index %lu read (ack queued)\n", index);
      } else {
        Serial.println("[MSGRO] read failed");
      }
      return;
    }
#ifndef MATEJA_BETA_REVISION
    if (strncmp(command + 4, "inject ", 7) == 0 && command[11] != '\0') {
      // Build a synthetic ntfy JSON event and funnel it through the same
      // ingest path the network stream uses.
      messagelogic::InboxMessage injected;
      char line[messagelogic::kMaxLineBytes];
      const std::int64_t now = clockTime.snapshot().valid
                                   ? clockTime.snapshot().epochSeconds
                                   : 0;
      const int written = std::snprintf(
          line, sizeof(line),
          "{\"id\":\"inject%lld\",\"time\":%lld,\"event\":\"message\","
          "\"title\":\"Luka\",\"message\":\"%s\"}",
          static_cast<long long>(now), static_cast<long long>(now),
          command + 11);
      if (written > 0 &&
          messagelogic::preIngestLine(line, written, injected) ==
              messagelogic::IngestResult::kAccepted) {
        const MessageService::AddResult added =
            messageService.addIncoming(injected);
        if (added == MessageService::AddResult::kAccepted) {
          messageService.saveProcessedId(injected.id);
          showHome();
          Serial.printf("[MSGRO] injected id=%s\n", injected.id);
        } else {
          Serial.println("[MSGRO] inject failed");
        }
        return;
      }
      Serial.println("[MSGRO] invalid inject text");
      return;
    }
    if (strncmp(command + 4, "processed", 9) == 0 &&
        (command[13] == '\0' || command[13] == ' ')) {
      if (command[13] == ' ') {
        const char* rest = command + 14;
        if (std::strcmp(rest, "clear") == 0) {
          if (messageService.resetProcessedId()) {
            Serial.println("[MSGRO] processed cleared");
          } else {
            Serial.println("[MSGRO] processed clear failed");
          }
          return;
        }
        const std::size_t idLength = std::strlen(rest);
        bool printable = idLength > 0;
        for (std::size_t index = 0; printable && index < idLength; ++index) {
          const char value = rest[index];
          if (value < 0x20 || value > 0x7E) {
            printable = false;
          }
        }
        if (printable && idLength < messagelogic::kMaxIdBytes &&
            messageService.saveProcessedId(rest)) {
          Serial.printf("[MSGRO] processed set id=%s\n", rest);
        } else {
          Serial.println("[MSGRO] processed set failed");
        }
        return;
      }
      messageService.printStatus();
      return;
    }
    Serial.println(
        "[MSGRO_CMD] usage: !msg, !msg list, !msg unread, !msg read INDEX, "
        "!msg ack, !msg inject <text>, !msg processed <id>|clear");
#endif
    return;
  }
  if (strncmp(command, "gift-reset", 10) == 0 &&
      (command[10] == '\0' || command[10] == ' ')) {
    // Clearing the persisted alarm/config state is NOT part of this command.
    // It removes user/test state only:
    //   - all local messages (read/unread/seen metadata lives inside the
    //     store lines, so removing the store clears them together)
    //   - any Ringing / Snoozed / test-alarm transient engine state
    //   - the persisted handled_occurrence
    // The ntfy checkpoint (processed.json) is preserved so the stream resumes
    // after the last accepted message without replaying retained ones.
    if (immichSync != nullptr && !immichSync->abortForReset()) {
      pendingReset = PendingReset::Gift;
      pendingResetRequestedAtMs = millis();
      Serial.println("[GIFT_RESET] deferred reason=photo_worker");
      return;
    }
    alarmAudio.stop();
    const bool messagesCleared = messageService.clearAll();
    if (alarmService.state() == alarmclock::AlarmState::Ringing ||
        alarmService.state() == alarmclock::AlarmState::Snoozed) {
      alarmService.stop(clockTime.snapshot());
    }
    alarmAudio.stop();
    const bool handledCleared = alarmService.resetHandledDay();
    showHome();
    const MessageStatus status = messageService.status();
    Serial.printf(
        "[GIFT_RESET] messages=%u unread=%u handled=%s state=%s origin=%s "
        "messages_cleared=%s handled_cleared=%s\n",
        static_cast<unsigned>(messageService.count()),
        static_cast<unsigned>(status.unreadCount),
        alarmService.handledOccurrence() == 0 ? "none" : "set",
        "armed", "none", messagesCleared ? "yes" : "no",
        handledCleared ? "yes" : "no");
    return;
  }
  if (strncmp(command, "gift-reset-full", 15) == 0 &&
      (command[15] == '\0' || command[15] == ' ')) {
    if (!sdIsMounted) {
      Serial.println("[FULL_RESET] fail reason=sd");
      return;
    }
    if (immichSync != nullptr && !immichSync->abortForReset()) {
      pendingReset = PendingReset::Full;
      pendingResetRequestedAtMs = millis();
      Serial.println("[FULL_RESET] deferred reason=photo_worker");
      return;
    }
    alarmAudio.stop();
    // Full reset is an SD rebuild only. Stop alarm audio and resolve any
    // transient ringing state; flash, C3, RTC and calibration are untouched.
    if (alarmService.state() == alarmclock::AlarmState::Ringing ||
        alarmService.state() == alarmclock::AlarmState::Snoozed) {
      alarmService.stop(clockTime.snapshot());
    }
    alarmAudio.stop();
    FullResetCounts counts;
    wipeSdDirectory("/", counts);
    refreshHomeIfVisible();
    Serial.printf(
        "[FULL_RESET] removed=%lu kept=%lu photos_kept=%lu "
        "manifest_kept=%lu\n",
        counts.removed, counts.photosKept + counts.manifestKept,
        counts.photosKept, counts.manifestKept);
    return;
  }
  if (strncmp(command, "ntfy", 4) == 0) {
#if defined(MATEJA_NTFY_ARCH_BENCHMARK)
    if (strcmp(command, "ntfy bench A") == 0 || strcmp(command, "ntfy bench B") == 0) {
      Serial.println("[NTFY] retired A/B hook; single-owner persistent actor only");
      return;
    }
    if (strcmp(command, "ntfy bench touch") == 0) {
      ntfybench::injectAtMs = millis()+50; return;
    }
#endif
    const char* rest = command + 4;
    if (*rest == '\0' || *rest == ' ') {
      if (*rest == ' ' && strncmp(rest + 1, "reconnect", 9) == 0 &&
          (rest[10] == '\0' || rest[10] == ' ')) {
        ntfyClient.reconnectNow();
        Serial.println("[NTFY] reconnect scheduled");
        return;
      }
      #if defined(MATEJA_WORKER_DIAGNOSTIC_MODE)
      if (*rest == ' ' && std::strcmp(rest + 1, "diagnostic-connect") == 0) {
        diagnosticNtfyAuthorized = true;
        ntfyClient.setPaused(false);
        Serial.println("[NTFY_DIAG] one-shot stream connect authorized");
        return;
      }
      if (*rest == ' ' && std::strcmp(rest + 1, "diagnostic-pause") == 0) {
        diagnosticNtfyAuthorized = false;
        ntfyClient.setPaused(true);
        Serial.println("[NTFY_DIAG] stream paused by diagnostic");
        return;
      }
      #endif
#ifndef MATEJA_BETA_REVISION
      if (*rest == ' ' && strncmp(rest + 1, "tls-test ", 9) == 0) {
        const char* mode = rest + 10;
        const bool legacy = std::strcmp(mode, "legacy") == 0;
        const bool fixed = std::strcmp(mode, "fixed") == 0;
        Serial.printf("[NTFY_TLS] test request=%s mode=%s\n",
                      (legacy || fixed) && ntfyClient.startLifecycleTest(10, legacy)
                          ? "accepted" : "rejected", mode);
        return;
      }
#endif
      ntfyClient.printStatus();
      return;
    }
    Serial.println("[NTFY] usage: !ntfy, !ntfy reconnect");
    return;
  }
  if(!strncmp(command,"localmem",8)&&(command[8]==0||command[8]==' ')){
    const char* action=command[8]==' '?command+9:"list";
    // USB maintenance only, exact ID, no bulk action, no concurrent owners,
    // gallery or alarm. Never emit photo contents or credentials.
    const bool safe=sdIsMounted&&!setupPortal.active()&&!browsingMemories()&&alarmService.state()==alarmclock::AlarmState::Armed&&!alarmAudio.isPlaying()&&!soundPreviewRequest.pending()&&minutesUntilNextScheduledAlarm()>15&&networkLease().owner()==NetworkOwner::None&&(!immichSync||(!immichSync->active()&&!immichSync->pending()&&immichSync->processingQuiescent()))&&(!otaService||!otaService->needsNetworkExclusivity());
    if(!safe){Serial.println("[LOCALMEM] busy");return;}
    if(!strcmp(action,"list")){unsigned count=0;for(unsigned slot=0;slot<localmem::kSlots;slot++){localmem::MaintenanceRow row{};if(localmem::maintenanceRecord(slot,row)){Serial.printf("[LOCALMEM] slot=%u id=%s state=%u remote=%u asset=%s sync=%d syncState=%u block=%u attempts=%u failures=%u nextEpoch=%u binding=%d original=%u\n",slot,row.id,row.state,row.remote,*row.asset?row.asset:"none",int(row.syncCopy),unsigned(row.syncState),unsigned(row.block),unsigned(row.attempts),unsigned(row.failures),unsigned(row.nextEpoch),int(row.bindingCopy),unsigned(row.originalPresent));++count;}}Serial.printf("[LOCALMEM] count=%u paused=%u\n",count,unsigned(localmem::backgroundPaused()));return;}
    if(!strncmp(action,"retry ",6)){char id[40]{};const char* text=action+6;if(strlen(text)==33&&!strcmp(text+29," YES")){memcpy(id,text,29);Serial.printf("[LOCALMEM] retry=%s\n",PortalServices::retryReviewedLocal(id));return;}}
    if(!strncmp(action,"delete ",7)){char id[40]{};const char* text=action+7;if(strlen(text)==33&&!strcmp(text+29," YES")){memcpy(id,text,29);Serial.printf("[LOCALMEM] deleted=%u id=%s\n",unsigned(localmem::maintenanceDelete(id)),id);return;}}
    if(!strcmp(action,"resume YES")){Serial.printf("[LOCALMEM] resume=%u\n",unsigned(localmem::acknowledgeRemotePause()));return;}
    Serial.println("[LOCALMEM] exact ID and YES required");return;
  }
  if (strncmp(command, "photos", 6) == 0 &&
      (command[6] == '\0' || command[6] == ' ')) {
    const char* action = command[6] == ' ' ? command + 7 : "status";
    if (std::strcmp(action, "sync") == 0) {
      if (immichSync != nullptr) immichSync->requestSync();
      else Serial.println("[PHOTO_SYNC] unavailable");
    } else if (std::strcmp(action, "adopt-remote") == 0) {
      if (immichSync != nullptr) immichSync->requestAdoptRemote();
      else Serial.println("[PHOTO_SYNC] unavailable");
    } else if (std::strcmp(action, "status") == 0) {
      if (immichSync != nullptr) immichSync->printStatus();
      else Serial.println("[PHOTO_SYNC] unavailable");
#ifndef MATEJA_BETA_REVISION
    } else if (strncmp(action, "worker-delay ", 13) == 0) {
      const char* value = action + 13;
      const char* separator = std::strchr(value, ' ');
      unsigned long delayMs = 0;
      if (immichSync == nullptr || separator == nullptr ||
          !parseUnsigned(separator + 1, 30000, delayMs)) {
        Serial.println("[PHOTO_WORKER] usage: !photos worker-delay decode|compose|encode MS");
        return;
      }
      PhotoProcessingWorker::State phase = PhotoProcessingWorker::State::kIdle;
      const size_t phaseLength = static_cast<size_t>(separator - value);
      if (phaseLength == 6 && std::strncmp(value, "decode", 6) == 0) {
        phase = PhotoProcessingWorker::State::kDecoding;
      } else if (phaseLength == 7 && std::strncmp(value, "compose", 7) == 0) {
        phase = PhotoProcessingWorker::State::kComposing;
      } else if (phaseLength == 6 && std::strncmp(value, "encode", 6) == 0) {
        phase = PhotoProcessingWorker::State::kEncoding;
      } else {
        Serial.println("[PHOTO_WORKER] invalid phase");
        return;
      }
      immichSync->setWorkerDevelopmentDelay(phase,
                                            static_cast<uint32_t>(delayMs));
      Serial.printf("[PHOTO_WORKER] delay phase=%.*s ms=%lu\n",
                    static_cast<int>(phaseLength), value, delayMs);
    } else if (strncmp(action, "worker-busy ", 12) == 0) {
      const char* phase = action + 12;
      const bool recognized =
          std::strcmp(phase, "decode") == 0 ||
          std::strcmp(phase, "compose") == 0 ||
          std::strcmp(phase, "encode") == 0;
      Serial.printf("[PHOTO_WORKER_TEST] busy request=%s phase=%s\n",
                    recognized && immichSync != nullptr &&
                        immichSync->requestDevelopmentBusy(phase)
                        ? "accepted" : "rejected",
                    phase);
    } else if (std::strcmp(action, "worker-test") == 0) {
      Serial.printf("[PHOTO_WORKER_TEST] request=%s\n",
                    immichSync != nullptr && immichSync->requestWorkerSelfTest()
                        ? "accepted" : "rejected");
    } else if (strncmp(action, "worker-file ", 12) == 0) {
      const char* path = action + 12;
      Serial.printf("[PHOTO_WORKER_TEST] source request=%s path=%s\n",
                    immichSync != nullptr &&
                            immichSync->requestWorkerFileSelfTest(path)
                        ? "accepted" : "rejected",
                    path);
    #if defined(MATEJA_WORKER_DIAGNOSTIC_MODE)
    } else if (strncmp(action, "worker-cancel ", 14) == 0) {
      const char* value = action + 14;
      const char* separator = std::strchr(value, ' ');
      PhotoProcessingWorker::State phase = PhotoProcessingWorker::State::kIdle;
      if (separator != nullptr) {
        const size_t length = static_cast<size_t>(separator - value);
        if (length == 6 && std::strncmp(value, "decode", 6) == 0) {
          phase = PhotoProcessingWorker::State::kDecoding;
        } else if (length == 7 && std::strncmp(value, "compose", 7) == 0) {
          phase = PhotoProcessingWorker::State::kComposing;
        } else if (length == 6 && std::strncmp(value, "encode", 6) == 0) {
          phase = PhotoProcessingWorker::State::kEncoding;
        }
      }
      Serial.printf("[PHOTO_CANCEL_DIAG] request=%s phase=%.*s\n",
                    immichSync != nullptr && separator != nullptr &&
                            immichSync->requestWorkerPhaseCancellation(separator + 1, phase)
                        ? "accepted" : "rejected",
                    separator != nullptr ? static_cast<int>(separator - value) : 0,
                    value);
    #endif
    } else if (strncmp(action, "worker-stage ", 13) == 0) {
      const char* value = action + 13;
      const char* separator = std::strchr(value, ' ');
      if (std::strcmp(value, "raster-stress") == 0) {
        Serial.printf("[PHOTO_WORKER_TEST] stage request=%s mode=raster-stress\n",
                      immichSync != nullptr && immichSync->requestWorkerStageSelfTest(
                          "", PhotoProcessingWorker::DevelopmentStage::kRasterWriteStress)
                          ? "accepted" : "rejected");
      } else if (separator == nullptr) {
        Serial.println("[PHOTO_WORKER_TEST] usage=worker-stage decode-only|decode-raster PATH|raster-stress");
      } else {
        const size_t modeLength = static_cast<size_t>(separator - value);
        const auto stage = modeLength == 11 && std::strncmp(value, "decode-only", 11) == 0
            ? PhotoProcessingWorker::DevelopmentStage::kDecodeOnly
            : modeLength == 13 && std::strncmp(value, "decode-raster", 13) == 0
            ? PhotoProcessingWorker::DevelopmentStage::kDecodeRaster
            : PhotoProcessingWorker::DevelopmentStage::kRasterWriteStress;
        const bool recognized = (modeLength == 11 && std::strncmp(value, "decode-only", 11) == 0) ||
            (modeLength == 13 && std::strncmp(value, "decode-raster", 13) == 0) ||
            (modeLength == 13 && std::strncmp(value, "raster-stress", 13) == 0);
        Serial.printf("[PHOTO_WORKER_TEST] stage request=%s mode=%.*s path=%s\n",
                      recognized && immichSync != nullptr &&
                          immichSync->requestWorkerStageSelfTest(separator + 1, stage)
                          ? "accepted" : "rejected",
                      static_cast<int>(modeLength), value, separator + 1);
      }
    #if defined(MATEJA_WORKER_DIAGNOSTIC_MODE)
    } else if (std::strcmp(action, "readonly-probe") == 0) {
      if (!immichSync->requestDiagnosticReadOnlyProbe()) {
        Serial.println("[IMMICH_DIAG] readonly_get=rejected reason=busy");
      } else {
        Serial.println("[IMMICH_DIAG] readonly_get=queued");
      }
    #endif
    } else if (std::strcmp(action, "worker-render") == 0) {
      Serial.printf("[PHOTO_WORKER_TEST] render=%s\n",
                    immichSync != nullptr && immichSync->renderWorkerSelfTest()
                        ? "ok" : "failed");
    } else if (std::strcmp(action, "test-isolation on") == 0 ||
               std::strcmp(action, "test-isolation off") == 0) {
      const bool enabled = action[15] == 'o' && action[16] == 'n';
      if (immichSync != nullptr) immichSync->setMaintenanceIsolation(enabled);
#endif
    } else {
      Serial.println("[IMMICH] usage: !photos sync|status|adopt-remote");
    }
    return;
  }
  if (!strncmp(command,"sound",5) && (command[5]==0 || command[5]==' ')) {
    const char* action=command[5] ? command+6 : "status";
    if (!strcmp(action,"status")) {
      Serial.printf("[SOUND] selected=%s\n",alarmAudio.selectedSound()[0]?alarmAudio.selectedSound():"default");
      if (otaService) otaService->printStatus();
    } else if (!strcmp(action,"list")) {
      soundlogic::Choice choices[16]; bool truncated;
      const size_t count=alarmAudio.listSounds(choices,16,truncated);
      for(size_t n=0;n<count;++n)
        Serial.printf("[SOUND] id=%s version=%s name=%s\n",choices[n].id,choices[n].version,
                      AlarmAudio::soundDisplayName(choices[n].id)?AlarmAudio::soundDisplayName(choices[n].id):choices[n].id);
      Serial.printf("[SOUND] list_count=%u truncated=%u\n",unsigned(count),unsigned(truncated));
    } else if (alarmService.state()!=alarmclock::AlarmState::Armed || alarmAudio.isPlaying() ||
               minutesUntilNextScheduledAlarm()<=kOtaAlarmSafetyMinutes || setupPortal.active()) {
      Serial.println("[SOUND] alarm/setup safety window active");
    } else if (!strcmp(action,"catalog")) {
      Serial.printf("[SOUND] catalog=%s\n",otaService && setupPortal.stationRestored() && otaService->requestCatalog()?"accepted":"rejected");
    } else if (!strncmp(action,"sync ",5)) {
      Serial.printf("[SOUND] sync=%s\n",otaService && setupPortal.stationRestored() &&
                    otaService->requestSound(action+5)?"accepted":"rejected");
    } else if (!strcmp(action,"select default")) {
      Serial.printf("[SOUND] selected=%s\n",alarmAudio.selectSound("default",nullptr)?"default":"rejected");
    } else if (!strncmp(action,"select ",7)) {
      char id[32],ver[24],tail;
      bool ok=sscanf(action+7,"%31s %23s %c",id,ver,&tail)==2 &&
              (!otaService || !otaService->needsNetworkExclusivity()) &&
              alarmAudio.selectSound(id,ver);
      Serial.printf("[SOUND] select=%s\n",ok?"accepted":"rejected");
    } else Serial.println("[SOUND] usage: !sound status|list|catalog|sync ID|select ID VERSION|select default");
    return;
  }
  if (strncmp(command, "ota", 3) == 0 &&
      (command[3] == '\0' || command[3] == ' ')) {
    if (otaService == nullptr) {
      Serial.println("[OTA] unavailable");
      return;
    }
    const char* action = command[3] == ' ' ? command + 4 : "status";
    if (std::strcmp(action, "status") == 0) {
      otaService->printStatus();
    } else if (std::strcmp(action, "check") == 0) {
      Serial.printf("[OTA] check request=%s\n",
                    !setupPortal.stationRestored() ? "rejected" :
                     otaService->requestCheck() ? "accepted" : "rejected");
    } else if (std::strcmp(action, "update") == 0) {
      Serial.printf("[OTA] update request=%s\n",
                    !setupPortal.stationRestored() ? "rejected" :
                     otaService->requestUpdate() ? "accepted" : "rejected");
    } else {
      Serial.println("[OTA] usage: !ota status|check|update");
    }
    return;
  }
  if (strncmp(command, "c3", 2) == 0) {
    const char* rest = command + 2;
    if (*rest == ' ' && strncmp(rest + 1, "ping", 4) == 0 &&
        (rest[5] == '\0' || rest[5] == ' ')) {
      rtcLink.requestStatus();
      Serial.println("[C3] status request queued");
      return;
    }
    Serial.printf(
        "[C3] link=%s compat=%s rtc=%s epoch=%u switch=%s volume=%s "
        "last_seen_ms=%lld\n",
        rtcLink.connected() ? "connected" : "down",
        rtcLink.protocolCompatible() ? "yes" : "no",
        rtcLink.rtcValid() ? "yes" : "no",
        static_cast<unsigned>(rtcLink.rtcEpoch()),
        rtcLink.alarmSwitchKnown()
            ? (rtcLink.alarmSwitchOn() ? "on" : "off")
            : "none",
        rtcLink.volumeKnown() ? "yes" : "no",
        static_cast<long long>(rtcLink.lastSeenMs()));
    return;
  }
  if (strncmp(command, "rtc", 3) == 0) {
    const char* rest = command + 3;
#if defined(MATEJA_RTC_SCHEDULE_DIAGNOSTIC)
    if (std::strcmp(rest, " online") == 0) {
      if (!rtcTestOnline) {
        clockTime.begin();
        rtcTestOnline = true;
      }
      return;
    }
    if (std::strcmp(rest, " fixture-clean") == 0) {
      SdArbiter::Guard sd(25);
      if (sd && rtcTestOwnsFixture && SD.remove(kRtcTestInvalidWavPath)) {
        rtcTestOwnsFixture = false;
        Serial.println("[RTC_DIAG] invalid WAV fixture removed");
      }
      return;
    }
    const bool scheduleNextMinute = std::strcmp(rest, " schedule-next") == 0;
    const bool scheduleWithPhoto = std::strcmp(rest, " schedule-photo") == 0;
    const bool scheduleInvalidWav = std::strcmp(rest, " schedule-invalid") == 0;
    if (scheduleNextMinute || scheduleWithPhoto || scheduleInvalidWav ||
        std::strcmp(rest, " schedule") == 0) {
      if (!clockTime.snapshot().valid || !alarmService.hardwareAllowed()) {
        Serial.println("[RTC_DIAG] schedule rejected: valid time or switch unavailable");
        return;
      }
      if (scheduleInvalidWav) {
        SdArbiter::Guard sd(25);
        if (!sd || !sdIsMounted || SD.exists(kRtcTestInvalidWavPath)) {
          Serial.println("[RTC_DIAG] invalid WAV fixture path unavailable");
          return;
        }
        // PCM16 mono / 22,050 Hz header declaring 4 KiB of missing PCM data.
        constexpr uint8_t header[] = {
          'R', 'I', 'F', 'F', 36, 16, 0, 0, 'W', 'A', 'V', 'E',
          'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 1, 0,
          0x22, 0x56, 0, 0, 0x44, 0xac, 0, 0, 2, 0, 16, 0,
          'd', 'a', 't', 'a', 0, 16, 0, 0,
        };
        File fixture = SD.open(kRtcTestInvalidWavPath, FILE_WRITE);
        rtcTestOwnsFixture = static_cast<bool>(fixture);
        if (!fixture || fixture.write(header, sizeof(header)) != sizeof(header)) {
          Serial.println("[RTC_DIAG] invalid WAV fixture write failed");
          return;
        }
        fixture.close();
        Serial.println("[RTC_DIAG] truncated WAV fixture created");
      }
      const time_t epoch = static_cast<time_t>(clockTime.snapshot().epochSeconds);
      const time_t nextMinute = epoch - epoch % 60 + 60;
      const time_t due = !scheduleNextMinute && epoch % 60 >= 50
                             ? nextMinute + 60
                             : nextMinute;
      struct tm local{};
      localtime_r(&due, &local);
      auto next = alarmService.config();
      next.softwareEnabled = true;
      next.daysMask = 127;
      next.hour = local.tm_hour;
      next.minute = local.tm_min;
      next.volume = 35;
      next.snoozeMinutes = 1;
      const bool accepted = alarmService.setRamTestSchedule(next);
      if (accepted) {
        rtcTestSchedule = true;
        rtcTestInvalidWav = scheduleInvalidWav;
        rtcTestPhotoEpoch = scheduleWithPhoto ? due - 1 : 0;
        rtcTestPhotoSecondStartedMs = 0;
      }
      Serial.printf("[RTC_DIAG] ram_schedule=%s due=%lld local=%02d:%02d\n",
                    accepted ? "yes" : "no", static_cast<long long>(due),
                    local.tm_hour, local.tm_min);
      return;
    }
#endif
    if (*rest == ' ' && strncmp(rest + 1, "sync", 4) == 0 &&
        (rest[5] == '\0' || rest[5] == ' ')) {
      if (clockTime.source() != timesource::Source::kNtp ||
          !clockTime.snapshot().valid) {
        Serial.println("[RTC] no trusted time to sync yet");
      } else if (rtcLink.forceSync(clockTime.snapshot().epochSeconds)) {
        Serial.println("[RTC] sync queued");
      } else {
        Serial.println("[RTC] sync not queued");
      }
      return;
    }
    clockTime.printStatus();
    rtcLink.printStatus();
    Serial.printf("[RTC] estimated_epoch=%lld\n",
                  static_cast<long long>(rtcLink.estimatedRtcEpoch()));
#if defined(MATEJA_RTC_SCHEDULE_DIAGNOSTIC)
    Serial.printf("[RTC_DIAG] clock_epoch=%lld\n",
                  static_cast<long long>(clockTime.snapshot().epochSeconds));
#endif
    Serial.printf("[RTC] clock_source=%s\n",
                  clockTime.source() == timesource::Source::kNtp
                      ? "ntp"
                      : clockTime.source() == timesource::Source::kRtc
                            ? "ds1302"
                            : "none");
    return;
  }
#ifndef MATEJA_BETA_REVISION
  if (strcmp(command, "emoji") == 0) {
    constexpr uint16_t kBg = 0x1082;
    display.fillRect(0, 40, 320, 180, kBg);
    struct { const char* ch; int16_t x; } tests[] = {
      {"❤", 10}, {"😊", 70}, {"🥰", 130}, {"😘", 190}, {"👍", 250}
    };
    uint32_t t0 = millis();
    for (auto& t : tests) {
      emojiService.draw(t.ch, t.x, 50, 48);
    }
    uint32_t t1 = millis();
    Serial.printf("[EMOJI] 5 emojis at 48px = %u ms\n",
                  static_cast<unsigned>(t1 - t0));
    return;
  }
#endif
  if (strncmp(command, "alarm", 5) == 0) {
    executeAlarmCommand(command);
    return;
  }
#ifndef MATEJA_BETA_REVISION
  if (strncmp(command, "audiofail", 9) == 0 &&
      (command[9] == '\0' || command[9] == ' ')) {
    // Development/test-only hook (NOT production): forces the WAV to never
    // prove, making the delayed-melody fallback reproducible on demand.
    const char* state = command[9] == ' ' ? command + 10 : "";
    if (std::strcmp(state, "on") == 0) {
      alarmAudio.setForcedWavFail(true);
    } else if (std::strcmp(state, "off") == 0) {
      alarmAudio.setForcedWavFail(false);
    } else {
      Serial.println("[ALARM_AUDIO] usage: !audiofail on|off");
    }
    return;
  }
#endif
  if (strncmp(command, "wavraw ", 7) == 0 && command[7] != '\0') {
    if (!sdIsMounted) {
      Serial.println("[WAV_UPLOAD] fail reason=sd path=");
      return;
    }
    unsigned long byteCount = 0;
    if (!parseUnsigned(command + 7, 8UL * 1024UL * 1024UL, byteCount) ||
        byteCount < 100) {
      Serial.println("[WAV_UPLOAD] fail reason=size path=");
      return;
    }
    if (wavPendingBytes != 0) {
      Serial.println("[WAV_UPLOAD] fail reason=busy path=");
      return;
    }
    drainSerial();
    wavPendingBytes = static_cast<uint32_t>(byteCount);
    Serial.printf("WAVREADY %lu\n", byteCount);
    Serial.flush();
    return;
  }
  if (command[0] == 'v' && command[1] == ' ') {
    unsigned long value = 0;
    if (parseUnsigned(command + 2, 100, value) &&
        alarmService.setVolume(static_cast<uint8_t>(value))) {
      alarmAudio.setVolume(static_cast<uint8_t>(value));
      alarmService.printStatus();
    } else {
      Serial.println("[ALARM] invalid volume or save failed");
    }
    return;
  }
  if (command[0] == 'b' && command[1] == ' ') {
    unsigned long value = 0;
    if (parseUnsigned(command + 2, UINT8_MAX, value)) {
      brightness.set(static_cast<uint8_t>(value));
      brightnessChangedAt = millis();
      brightnessPending = true;
      brightness.printStatus();
    } else {
      Serial.println("[BRIGHTNESS] invalid value");
    }
    return;
  }
  if (strncmp(command, "putfile ", 8) == 0) {
    // !putfile <path> <byteCount>
    const char* pathArg = command + 8;
    const char* space = std::strchr(pathArg, ' ');
    if (space != nullptr && space > pathArg) {
      unsigned long byteCount = 0;
      // Worker acceptance uses real Immich preview renditions (up to 373 KiB
      // in the current representative set). This remains a bounded manual
      // maintenance upload, well below the production rendition ceiling.
      if (parseUnsigned(space + 1, 512UL * 1024UL, byteCount) && byteCount > 0) {
        const size_t pathLen = static_cast<size_t>(space - pathArg);
        if (pathLen < sizeof(uploadPath)) {
          std::memcpy(uploadPath, pathArg, pathLen);
          uploadPath[pathLen] = '\0';
          uploadPendingBytes = static_cast<uint32_t>(byteCount);
          drainSerial();
          Serial.printf("FILEREADY %lu\n", byteCount);
          Serial.flush();
          return;
        }
      }
    }
  }
  if (strncmp(command, "mkdir ", 6) == 0 && command[6] != '\0') {
    if (sdIsMounted) {
      Serial.printf(SD.mkdir(command + 6) ? "[MKDIR] created %s\n" : "[MKDIR] failed %s\n",
                    command + 6);
    } else {
      Serial.println("[MKDIR] sd not available");
    }
    return;
  }
  if (strncmp(command, "ls", 2) == 0 &&
      (command[2] == '\0' || command[2] == ' ')) {
    if (!sdIsMounted) {
      Serial.println("[LS] sd not available");
      return;
    }
    const char* dirPath = (command[2] == ' ') ? command + 3 : "/";
    File directory = SD.open(dirPath, FILE_READ);
    if (!directory || !directory.isDirectory()) {
      Serial.printf("[LS] open failed path=%s\n", dirPath);
      if (directory) directory.close();
      return;
    }
    uint16_t count = 0;
    for (File entry = directory.openNextFile(); entry;
         entry = directory.openNextFile()) {
      char path[128];
      const char* name = entry.name();
      if (name[0] == '/') {
        std::snprintf(path, sizeof(path), "%s", name);
      } else if (std::strcmp(dirPath, "/") == 0) {
        std::snprintf(path, sizeof(path), "/%s", name);
      } else {
        std::snprintf(path, sizeof(path), "%s/%s", dirPath, name);
      }
      if (entry.isDirectory()) {
        Serial.printf("[LS] %s/\n", path);
      } else {
        Serial.printf("[LS] %s bytes=%u\n", path,
                      static_cast<unsigned>(entry.size()));
      }
      entry.close();
      ++count;
    }
    directory.close();
    Serial.printf("[LS_END] dir=%s count=%u\n", dirPath,
                  static_cast<unsigned>(count));
    return;
  }
  if (strncmp(command, "rmfile ", 7) == 0 && command[7] != '\0') {
    if (!sdIsMounted) {
      Serial.println("[RMFILE] sd not available");
      return;
    }
    const char* path = command + 7;
    const std::size_t pathLength = std::strlen(path);
    const bool emojiPath = pathLength > 7 &&
                           std::strncmp(path, "/emoji/", 7) == 0;
    const bool pngFile = pathLength > 4 &&
                         std::strcmp(path + pathLength - 4, ".png") == 0;
    if (!emojiPath || !pngFile) {
      Serial.printf("[RMFILE] denied path=%s\n", path);
      return;
    }
    Serial.printf(SD.remove(path) ? "[RMFILE] removed %s\n"
                                  : "[RMFILE] failed path=%s\n",
                  path);
    return;
  }
}

void handleSerial() {
  static char buffer[64]{};
  static uint8_t length = 0;
  static bool discarding = false;
  while (Serial.available() > 0) {
    const char received = static_cast<char>(Serial.read());
    if (received == '\r') {
      continue;
    }
    if (received == '\n') {
      if (!discarding && length >= 2 && buffer[0] == '!') {
        buffer[length] = '\0';
        executeCommand(buffer + 1);
      }
      length = 0;
      discarding = false;
    } else if (discarding) {
      continue;
    } else if (received >= 0x20 && received <= 0x7E &&
               length < sizeof(buffer) - 1) {
      buffer[length++] = received;
    } else {
      length = 0;
      discarding = true;
    }
  }
}

void initializeTouch() {
  pinMode(pins::kTouchMiso, INPUT);
  pinMode(pins::kTouchMosi, OUTPUT);
  pinMode(pins::kTouchClock, OUTPUT);
  pinMode(pins::kTouchChipSelect, OUTPUT);
  pinMode(pins::kTouchInterrupt, INPUT);
  digitalWrite(pins::kTouchClock, LOW);
  digitalWrite(pins::kTouchChipSelect, HIGH);
  // Eight completed taps cover a short burst while rendering or administrative
  // work occupies the main loop. Debounce still permits one event per physical
  // tap; rendering remains serialized here.
  touchTapQueue = xQueueCreate(8, sizeof(QueuedTouchTap));
  if (touchTapQueue == nullptr ||
      xTaskCreatePinnedToCore(touchTask, "touch", 3072, nullptr,
                              tskIDLE_PRIORITY + 1, &touchTaskHandle, 0) != pdPASS) {
    Serial.println("[TOUCH] sampler unavailable");
  } else {
    Serial.println("[TOUCH] sampler core=0 period_ms=5");
  }
}

void drawLoadingScreen() {
  display.fillScreen(kFallbackBackground);
  unicodeText.setFont(u8g2_font_9x15_te);
  unicodeText.setFontMode(1);
  unicodeText.setForegroundColor(kWarmWhite);
  constexpr char message[] = "Nalagam fotografije ...";
  const int16_t width = unicodeText.getUTF8Width(message);
  unicodeText.drawUTF8((display.width() - width) / 2, 124, message);
}

#ifndef MATEJA_BETA_REVISION
void drawAudioTestStep(uint8_t step, const char* name) {
  display.fillScreen(0x0000);
  char number[2] = {static_cast<char>('0' + step), '\0'};
  unicodeText.setFont(u8g2_font_logisoso92_tn);
  unicodeText.setFontMode(1);
  unicodeText.setForegroundColor(kWarmWhite);
  const int16_t numberWidth = unicodeText.getUTF8Width(number);
  unicodeText.drawUTF8((display.width() - numberWidth) / 2, 126, number);
  unicodeText.setFont(u8g2_font_9x15_te);
  unicodeText.setFontMode(1);
  unicodeText.setForegroundColor(0xEBAC);
  const int16_t nameWidth = unicodeText.getUTF8Width(name);
  unicodeText.drawUTF8(max<int16_t>(8, (display.width() - nameWidth) / 2), 180,
                       name);
  unicodeText.setFont(u8g2_font_6x12_te);
  unicodeText.setFontMode(1);
  unicodeText.setForegroundColor(0xAD55);
  constexpr char instruction[] = "ZVOK 4 SEKUNDE";
  const int16_t instructionWidth = unicodeText.getUTF8Width(instruction);
  unicodeText.drawUTF8((display.width() - instructionWidth) / 2, 218,
                       instruction);
  Serial.printf("[AUDIO_TEST] step=%u method=%s starting\n",
                static_cast<unsigned>(step), name);
  delay(1500);
}

void audioTestSilence() {
  noTone(pins::kAudio);
  ledcWriteTone(0, 0);
  ledcWriteTone(6, 0);
  ledcDetachPin(pins::kAudio);
  dacDisable(pins::kAudio);
  pinMode(pins::kAudio, OUTPUT);
  digitalWrite(pins::kAudio, LOW);
  display.fillScreen(0x0000);
  unicodeText.setFont(u8g2_font_helvB14_te);
  unicodeText.setFontMode(1);
  unicodeText.setForegroundColor(0xAD55);
  constexpr char label[] = "TIŠINA";
  const int16_t width = unicodeText.getUTF8Width(label);
  unicodeText.drawUTF8((display.width() - width) / 2, 130, label);
  delay(2000);
}

void runAudioDiagnostic() {
  alarmAudio.stop();
  const uint32_t stageMs = 4000;

  drawAudioTestStep(1, "digitalWrite 500 Hz");
  uint32_t startedAt = millis();
  while (millis() - startedAt < stageMs) {
    digitalWrite(pins::kAudio, HIGH);
    delayMicroseconds(1000);
    digitalWrite(pins::kAudio, LOW);
    delayMicroseconds(1000);
  }
  audioTestSilence();

  drawAudioTestStep(2, "Arduino tone 880 Hz");
  tone(pins::kAudio, 880);
  delay(stageMs);
  noTone(pins::kAudio);
  audioTestSilence();

  drawAudioTestStep(3, "LEDC kanal 0 880 Hz");
  ledcSetup(0, 880, 10);
  ledcAttachPin(pins::kAudio, 0);
  ledcWriteTone(0, 880);
  delay(stageMs);
  audioTestSilence();

  drawAudioTestStep(4, "LEDC kanal 6 1200 Hz");
  ledcSetup(6, 1200, 10);
  ledcAttachPin(pins::kAudio, 6);
  ledcWriteTone(6, 1200);
  delay(stageMs);
  audioTestSilence();

  drawAudioTestStep(5, "DAC kvadrat 700 Hz");
  startedAt = millis();
  while (millis() - startedAt < stageMs) {
    dacWrite(pins::kAudio, 230);
    delayMicroseconds(714);
    dacWrite(pins::kAudio, 25);
    delayMicroseconds(714);
  }
  dacWrite(pins::kAudio, 128);
  delay(900);

  drawAudioTestStep(6, "DAC stopnice 880 Hz");
  constexpr uint8_t waveform[] = {128, 166, 198, 220, 228, 220, 198, 166,
                                  128, 90,  58,  36,  28,  36,  58,  90};
  startedAt = millis();
  while (millis() - startedAt < stageMs) {
    for (uint8_t index = 0; index < sizeof(waveform); ++index) {
      dacWrite(pins::kAudio, waveform[index]);
      delayMicroseconds(71);
    }
  }
  dacWrite(pins::kAudio, 128);
  delay(900);

  Serial.println("[AUDIO_TEST] complete");
  showHome();
}

void runFocusedAudioTest() {
  alarmAudio.stop();
  drawAudioTestStep(2, "ARDUINO TONE 880 HZ");
  Serial.println("[AUDIO_TEST] focused Arduino tone active for 15 seconds");
  dacDisable(pins::kAudio);
  pinMode(pins::kAudio, OUTPUT);
  tone(pins::kAudio, 880);
  delay(15000);
  noTone(pins::kAudio);
  audioTestSilence();
  showHome();
}

uint16_t audioRead16(const uint8_t* value) {
  return static_cast<uint16_t>(value[0]) |
         static_cast<uint16_t>(value[1]) << 8;
}

uint32_t audioRead32(const uint8_t* value) {
  return static_cast<uint32_t>(value[0]) |
         static_cast<uint32_t>(value[1]) << 8 |
         static_cast<uint32_t>(value[2]) << 16 |
         static_cast<uint32_t>(value[3]) << 24;
}

void inspectAudioFile(const char* path) {
  File file = SD.open(path, FILE_READ);
  if (!file) {
    Serial.printf("[AUDIO_FILE] path=%s open=fail\n", path);
    return;
  }
  uint8_t riff[12];
  if (file.read(riff, sizeof(riff)) != sizeof(riff) ||
      memcmp(riff, "RIFF", 4) != 0 || memcmp(riff + 8, "WAVE", 4) != 0) {
    Serial.printf("[AUDIO_FILE] path=%s bytes=%u wav=no\n", path,
                  static_cast<unsigned>(file.size()));
    file.close();
    return;
  }
  uint16_t format = 0;
  uint16_t channels = 0;
  uint32_t rate = 0;
  uint16_t bits = 0;
  uint32_t dataBytes = 0;
  while (file.available() >= 8) {
    uint8_t chunk[8];
    if (file.read(chunk, sizeof(chunk)) != sizeof(chunk)) {
      break;
    }
    const uint32_t size = audioRead32(chunk + 4);
    const uint32_t start = file.position();
    if (memcmp(chunk, "fmt ", 4) == 0 && size >= 16) {
      uint8_t details[16];
      if (file.read(details, sizeof(details)) != sizeof(details)) {
        break;
      }
      format = audioRead16(details);
      channels = audioRead16(details + 2);
      rate = audioRead32(details + 4);
      bits = audioRead16(details + 14);
    } else if (memcmp(chunk, "data", 4) == 0) {
      dataBytes = size;
    }
    const uint32_t next = start + size + (size & 1U);
    if (next > file.size() || !file.seek(next)) {
      break;
    }
  }
  Serial.printf(
      "[AUDIO_FILE] path=%s bytes=%u wav=yes format=%u channels=%u "
      "rate=%u bits=%u data=%u compatible=%s\n",
      path, static_cast<unsigned>(file.size()), static_cast<unsigned>(format),
      static_cast<unsigned>(channels), static_cast<unsigned>(rate),
      static_cast<unsigned>(bits), static_cast<unsigned>(dataBytes),
      format == 1 && channels == 1 && rate == 22050 && bits == 16 &&
              dataBytes > 0
          ? "yes"
          : "no");
  file.close();
}

void inspectAudioFiles() {
  Serial.println("[AUDIO_SCAN] starting path=/clock/audio");
  File directory = SD.open("/clock/audio", FILE_READ);
  if (!directory || !directory.isDirectory()) {
    Serial.println("[AUDIO_SCAN] directory unavailable");
    directory.close();
    return;
  }
  uint16_t count = 0;
  for (File entry = directory.openNextFile(); entry;
       entry = directory.openNextFile()) {
    if (!entry.isDirectory()) {
      char path[128];
      const char* name = entry.name();
      if (name[0] == '/') {
        snprintf(path, sizeof(path), "%s", name);
      } else {
        snprintf(path, sizeof(path), "/clock/audio/%s", name);
      }
      entry.close();
      inspectAudioFile(path);
      ++count;
    } else {
      entry.close();
    }
  }
  directory.close();
  Serial.printf("[AUDIO_SCAN] complete files=%u\n",
                static_cast<unsigned>(count));
}

void runFrequencySweep() {
  alarmAudio.stop();
  constexpr uint16_t frequencies[] = {100, 200, 300, 400, 500, 700,
                                      880, 1200, 1600, 2200, 3000, 4000};
  display.fillScreen(0x0000);
  unicodeText.setFont(u8g2_font_helvB14_te);
  unicodeText.setFontMode(1);
  unicodeText.setForegroundColor(kWarmWhite);
  unicodeText.drawUTF8(20, 38, "FREKVENČNI TEST");
  ledcSetup(0, frequencies[0], 10);
  ledcAttachPin(pins::kAudio, 0);
  for (uint8_t index = 0;
       index < sizeof(frequencies) / sizeof(frequencies[0]); ++index) {
    display.fillRect(0, 55, 320, 185, 0x0000);
    char label[20];
    snprintf(label, sizeof(label), "%u Hz", frequencies[index]);
    unicodeText.setFont(u8g2_font_logisoso32_tf);
    unicodeText.setFontMode(1);
    unicodeText.setForegroundColor(0xEBAC);
    const int16_t width = unicodeText.getUTF8Width(label);
    unicodeText.drawUTF8((display.width() - width) / 2, 145, label);
    unicodeText.setFont(u8g2_font_6x12_te);
    unicodeText.setFontMode(1);
    unicodeText.setForegroundColor(0xAD55);
    unicodeText.drawUTF8(74, 205, "2 SEKUNDI ZVOKA");
    ledcWriteTone(0, frequencies[index]);
    Serial.printf("[AUDIO_SWEEP] frequency=%u\n",
                  static_cast<unsigned>(frequencies[index]));
    delay(2000);
    ledcWriteTone(0, 0);
    delay(750);
  }
  ledcDetachPin(pins::kAudio);
  digitalWrite(pins::kAudio, LOW);
  Serial.println("[AUDIO_SWEEP] complete");
  showHome();
}
#endif
}  // namespace

void setup() {
  Serial.setRxBufferSize(8192);
  Serial.begin(kSerialBaud);
  // Establish GPIO26's quiet state before display, SD, Wi-Fi or network setup
  // can run. This does not start an alarm or modify its saved configuration.
  alarmAudio.begin();
  delay(500);
  Serial.println("\nMateja Clock - Phase 4 Messages");
  DIAG_PRINTF("[BOOT] free_heap=%u reset_reason=%u\n", ESP.getFreeHeap(),unsigned(esp_reset_reason()));
#ifdef MATEJA_BETA_REVISION
  DIAG_PRINTF("[BETA] version=%s backend=tiny storage=2 git=%s\n",
                MATEJA_CLOCK_VERSION, MATEJA_BETA_REVISION);
#endif
#ifdef MATEJA_GRACE_DIAGNOSTIC
  storageStats();
#endif

  storage::begin();
  alarmService.begin(false);
  brightness.begin(storage::brightness());
  initializeTouch();
  displaySpi.begin(pins::kTftClock, pins::kTftMiso, pins::kTftMosi,
                   pins::kTftChipSelect);
  display.init(240, 320, SPI_MODE0);
  display.setRotation(1);
  display.invertDisplay(false);
  display.setTextWrap(false);
  unicodeText.begin(display);
  drawLoadingScreen();

  rtcLink.begin(Serial1);
#ifdef MATEJA_GRACE_DIAGNOSTIC
  if (storage::skipMount()) {
    Serial.println("[STORE] injected SD absence before SPI");
    photoStartResult = PhotoService::StartResult::kSdUnavailable;
  } else {
    photoStartResult = photos.begin(nullptr);
  }
#else
  photoStartResult = photos.begin(ImmichSyncService::recoverStorage);
#endif
  sdIsMounted = photoStartResult != PhotoService::StartResult::kSdUnavailable;
  const bool sdMounted = sdIsMounted;
  localmem::begin(sdMounted);
  PortalServices::device(rtcLink, sdMounted);
  PortalServices::clockSettings(alarmService, alarmAudio, brightness, minutesUntilNextScheduledAlarm);
  alarmAudio.setMediaAvailable(sdMounted);
  if (sdMounted) alarmService.begin(true);
  storage::migrateServices(sdMounted);
#ifndef MATEJA_GRACE_DIAGNOSTIC
  if (sdIsMounted) {
    SD.mkdir("/emoji");
    SD.mkdir("/emoji/32");
    SD.mkdir("/emoji/48");
  }
#else
  rtcTestSchedule = true;
  rtcTestRingLimitMs = 15500;
#endif

#if defined(MATEJA_RTC_SCHEDULE_DIAGNOSTIC)
  clockTime.begin(true);
#else
  clockTime.begin();
#endif
  clockTime.setFallbackEpochProvider([]() -> std::int64_t {
    return rtcLink.estimatedRtcEpoch();
  });
#if defined(MATEJA_GRACE_DIAGNOSTIC)
  // The passive TLS fixture must not advance the user's NTFY checkpoint.
  messageService.begin(false);
#else
  messageService.begin(sdMounted);
#endif
  otaService = new (std::nothrow) OtaService();
  PortalServices::updates(otaService);
  if (otaService == nullptr) {
    Serial.println("[OTA] allocation failed; OTA disabled");
  } else {
    otaService->begin(sdMounted);
  }
  immichSync = new (std::nothrow) ImmichSyncService(photos);
  PortalServices::attach(immichSync);
  if (immichSync == nullptr) {
    Serial.println("[PHOTO_SYNC] allocation failed; sync disabled");
  } else {
    immichSync->begin(sdMounted);
  }
#if defined(MATEJA_NTFY_ARCH_BENCHMARK) || defined(MATEJA_NTFY_OWNER_DIAGNOSTIC)
  anniversaryStateReady = false; // Never write real anniversary history in this experiment.
#else
  anniversaryStateReady = anniversaryState.begin(sdMounted);
#endif
  photos.setBottomGradient(true);
  PortalServices::anniversaryDate(anniversaryStateReady ? &anniversaryState : nullptr, clockTime);

  const ntfyconfig::Config& storedNtfy = loadNtfyConfig(sdMounted);
  NtfyClient::Config ntfyConfig;
  ntfyConfig.baseUrl = storedNtfy.baseUrl;
  ntfyConfig.inboxTopic = storedNtfy.inboxTopic;
  ntfyConfig.ackTopic = storedNtfy.ackTopic;
  ntfyConfig.token = storedNtfy.accessToken;
  ntfyConfig.channel = strtoul(storedNtfy.channel, nullptr, 10);
  ntfyConfig.caCert = kMATEJA_NTFY_CA_CERT;  // public GTS Root R4 trust anchor
  if (storedNtfy.caCert[0] != '\0') {
    ntfyConfig.caCert = storedNtfy.caCert;
  }
  if (sdMounted) ntfyClient.begin(ntfyConfig, messageService);
  PortalServices::notifications(ntfyClient, sdMounted ? ntfyRuntimeConfig : nullptr);

  homeScreen.setPhotoStartResult(photoStartResult);
  homeScreen.showInitial();
  markPhotoChanged();
  photos.printStats();
  Serial.println("[COMMANDS] !help");
  if (otaService != nullptr) {
    otaService->markSetupHealthy(storage::healthy() && touchTaskHandle &&
                                  (!sdMounted || SD.exists(kWavPath)));
  }
}

void updateMessagePopup() {
  // Preserve the pending letter behind priority screens and while sleeping;
  // it must not wake the display, delay an alarm, or hold the battery awake.
  if(screenMode!=ScreenMode::Home)return;
  const bool wasActive=messagePopup.active();
  messagePopup.update();
  if(brightness.screenBlanked()||volumeOverlayVisible)return;
  const bool newOffer=messagePopup.offer();
  if(newOffer||(wasActive&&!messagePopup.active()))homeScreen.refresh();
}

void loop() {
  if (wavPendingBytes != 0) {
    drawWavStatus();
    const WavUploader::Result result =
        wavUploader.receive(Serial, wavPendingBytes, kWavPath);
    wavPendingBytes = 0;
    drainSerial();
    Serial.printf("[WAV_UPLOAD] received=%u chunks=%u src_us=%u\n",
                  wavUploader.lastReceivedBytes(), wavUploader.chunksWritten(),
                  wavUploader.sourceMicros());
    printWavResult(result);
    showHome();
    return;
  }

  if (uploadPendingBytes != 0) {
    if (storage::servicePath(uploadPath)) {
      std::unique_ptr<char[]> data(uploadPendingBytes<=4096 ?
          new(std::nothrow) char[uploadPendingBytes] : nullptr);
      if (data && Serial.readBytes(data.get(),uploadPendingBytes)==uploadPendingBytes &&
          storage::upload(uploadPath,data.get(),uploadPendingBytes)) {
        Serial.printf("[FILE] received %u bytes to %s in 0 ms\n",uploadPendingBytes,uploadPath);
        if (!strcmp(uploadPath, wificonfig::kConfigPath)) {
          clockTime.setRadioOff(true);
          clockTime.begin();
        }
      } else Serial.println("[FILE] failed: configuration rejected");
    } else if (sdIsMounted) {
      // Auto-create parent directory
      char* lastSlash = std::strrchr(uploadPath, '/');
      if (lastSlash != nullptr && lastSlash != uploadPath) {
        *lastSlash = '\0';
        SD.mkdir(uploadPath);
        *lastSlash = '/';
      }
      File f = SD.open(uploadPath, FILE_WRITE);
      if (f) {
        uint8_t buf[512];
        uint32_t remaining = uploadPendingBytes;
        const uint32_t start = millis();
        while (remaining > 0) {
          const uint32_t count = min<uint32_t>(remaining, sizeof(buf));
          const int32_t read = Serial.readBytes(buf, static_cast<int>(count));
          if (read > 0) {
            f.write(buf, static_cast<size_t>(read));
            remaining -= static_cast<uint32_t>(read);
          } else if (millis() - start > 10000) {
            break;
          }
        }
        f.close();
        uint32_t duration = millis() - start;
        Serial.printf("[FILE] received %u bytes to %s in %u ms\n",
                      uploadPendingBytes, uploadPath, duration);
      } else {
        Serial.printf("[FILE] failed to open %s for writing\n", uploadPath);
      }
    } else {
      Serial.println("[FILE] sd not available");
    }
    uploadPendingBytes = 0;
    uploadPath[0] = '\0';
    drainSerial();
    return;
  }

  rtcLink.update();
  handlePhysicalInputs();
  // Alarm evaluation precedes touch rendering, serial administrative work and
  // message persistence. This does not make unrelated blocking work hard-RT.
  const bool minuteChanged = clockTime.update();
  if (
#if defined(MATEJA_NTFY_ARCH_BENCHMARK) || defined(MATEJA_NTFY_OWNER_DIAGNOSTIC)
      false &&
#endif
      clockTime.source() == timesource::Source::kNtp && clockTime.snapshot().valid) {
    rtcLink.synchronize(clockTime.snapshot().epochSeconds);
  }
#if defined(MATEJA_NTFY_ARCH_BENCHMARK)
  ntfybench::evaluate();
#endif
  static uint32_t lastEvaluationUs = 0;
  const uint32_t evaluationUs = micros();
  if (lastEvaluationUs) schedulerGap.record(evaluationUs - lastEvaluationUs);
  // Isolate the actual schedule evaluation gaps during this OTA operation
  // from setup, boot and previous operations. Include its last pump turn.
  static GapStats otaGaps;
  static bool measuringOta = false;
  if (measuringOta) otaGaps.record(evaluationUs - lastEvaluationUs);
  if (measuringOta && !otaService->needsNetworkExclusivity()) {
    otaGaps.print("ota_scheduler");
    otaGaps = {};
    measuringOta = false;
  }
  lastEvaluationUs = evaluationUs;
  if (alarmService.update(schedulerClock())) showRinging();
#ifdef MATEJA_UI_ACCEPTANCE
  if ((uiRamScheduled || alarmService.origin()==alarmclock::AlarmOrigin::Test) &&
      alarmService.state()==alarmclock::AlarmState::Ringing &&
      millis()-uiAlarmStartedAt>=8000) {
    if(stopAlarm(alarmaudit::StopSource::Serial)){
      Serial.println("[UI_ACCEPT] timed stop");
      showHome();
    }
  }
#endif
  if (!setupPortal.active())
    clockTime.updateStation(alarmService.state() == alarmclock::AlarmState::Ringing ||
                            alarmAudio.isPlaying());
  ntfyClient.setAudioMemoryRequirement(alarmAudio.additionalWavMemoryEstimate());
  if (ntfyowner::alarmGuard(clockTime.snapshot().valid,
      alarmService.state()!=alarmclock::AlarmState::Armed,minutesUntilNextScheduledAlarm())) {
    ntfyClient.setPaused(true);
  }
  handleSerial();
  handleTouch();
  updateSoundPreview();
#if defined(MATEJA_RTC_SCHEDULE_DIAGNOSTIC)
  if (rtcTestPhotoEpoch != 0 && clockTime.snapshot().epochSeconds == rtcTestPhotoEpoch &&
      screenMode == ScreenMode::Home) {
    const uint32_t nowMs = millis();
    if (rtcTestPhotoSecondStartedMs == 0) rtcTestPhotoSecondStartedMs = nowMs;
    if (nowMs - rtcTestPhotoSecondStartedMs >= 850) {
      rtcTestPhotoEpoch = 0;
      Serial.printf("[RTC_DIAG] due-adjacent slideshow render begin monotonic_ms=%lu previous_second_ms=%lu\n",
                    static_cast<unsigned long>(nowMs),
                    static_cast<unsigned long>(rtcTestPhotoSecondStartedMs));
      markPhotoChanged();
      homeScreen.randomPhoto();
      Serial.printf("[RTC_DIAG] due-adjacent slideshow render end after_ms=%lu\n",
                    static_cast<unsigned long>(millis() - nowMs));
    }
  }
  if (rtcTestSchedule && alarmService.origin() == alarmclock::AlarmOrigin::Scheduled &&
      alarmService.state() == alarmclock::AlarmState::Ringing &&
      millis() - rtcTestRingStartedMs >= rtcTestRingLimitMs) {
    if (stopAlarm(alarmaudit::StopSource::Serial)) {
      Serial.println("[RTC_DIAG] timed stop");
      showHome();
    }
  }
#endif
#if defined(MATEJA_TINY_PCM_WAV) && defined(MATEJA_NTFY_OWNER_DIAGNOSTIC)
  if (tinyTestVolume >= 0 && alarmService.origin() == alarmclock::AlarmOrigin::Test &&
      alarmService.state() == alarmclock::AlarmState::Ringing &&
      millis() - tinyTestStartedMs >= tinyTestLimitMs) {
    if (stopAlarm(alarmaudit::StopSource::Serial)) {
      alarmAudio.printStatus();
      Serial.println("[TINY_DIAG] timed stop");
      showHome();
    }
  }
  if (alarmService.state() == alarmclock::AlarmState::Armed) {
    tinyTestVolume = -1;
    alarmAudio.setDiagnosticWavPath(nullptr);
  }
#endif
  // Hold-to-repeat for Alarm Settings time buttons.
  if (screenMode == ScreenMode::AlarmSettings) {
    const uint32_t now = millis();
    if (touchIsStable) {
      alarmSettings.checkRepeatStart(touchDownX, touchDownY, now);
      alarmSettings.handleRepeat(true, touchDownX, touchDownY, now);
    } else {
      alarmSettings.handleRepeat(false, 0, 0, now);
    }
  }
  brightness.update();
  if (soundPreviewActive() && !soundPreviewAllowed()) cancelSoundPreview();
  const bool previewWasPlaying = alarmAudio.previewActive();
  alarmAudio.update();
  if (previewWasPlaying && !alarmAudio.previewActive()) {
    soundSelectionGrace.note(millis());
    if(alarmAudio.previewFailed())soundPreviewRequest.fail();
  }
  const auto audioNetworkOwner = networkLease().owner();
  if (alarmAudio.externalTakeoverPending() &&
      ((ntfyClient.quiescent() && audioNetworkOwner == NetworkOwner::None) ||
       tinyWavCanOverlapTls(audioNetworkOwner)) &&
      (immichSync == nullptr || immichSync->processingQuiescent())) {
    if (alarmAudio.tryDeferredExternal(true)) {
      Serial.printf("[PHOTO_WORKER] alarm_to_wav_ms=%lu\n",
                    static_cast<unsigned long>(alarmAudio.recognitionToWavMs()));
    }
  }
  // Post-Ringing switch confirmation: request fresh C3 status while an OFF edge
  // is being confirmed, drive the timeout, and only then act on the decision.
  if (alarmSwitchGuard.confirming()) {
    const uint32_t now = millis();
    if (alarmSwitchGuard.statusRequestDue(now)) {
      rtcLink.requestStatus();
      alarmSwitchGuard.noteStatusRequest(now);
    }
    handleSwitchDecision(alarmSwitchGuard.poll(now));
  }
  syncAlarmAuditRuntime();
  persistAlarmAudit();

  const bool ringing = alarmService.state() == alarmclock::AlarmState::Ringing;
  if (!ringing && pendingReset != PendingReset::None) {
    const bool quiescent = immichSync == nullptr || immichSync->processingQuiescent();
    if (quiescent) {
      const PendingReset reset = pendingReset;
      pendingReset = PendingReset::None;
      executeCommand(reset == PendingReset::Full ? "gift-reset-full"
                                                 : "gift-reset");
      return;
    }
    if (millis() - pendingResetRequestedAtMs >= kResetWorkerTimeoutMs) {
      Serial.println(pendingReset == PendingReset::Full
                         ? "[FULL_RESET] rejected reason=worker_timeout"
                         : "[GIFT_RESET] rejected reason=worker_timeout");
      pendingReset = PendingReset::None;
    }
  }

  const auto foregroundProgress=PortalServices::uploadBatchProgress();
  const bool foregroundUpload=foregroundProgress.active,explicitForeground=foregroundUpload&&foregroundProgress.explicitClose;
  const bool foregroundVisible=foregroundUpload||foregroundProgress.summary;
  const uint32_t powerNow=millis();
  const bool powerProtected=ringing||alarmAudio.isPlaying()||soundPreviewRequest.pending()||setupPortal.active()||foregroundVisible||screenMode==ScreenMode::OtaTransfer||monthlySyncActive()||browsingMemories()||(otaService&&otaService->needsNetworkExclusivity());
  const auto powerOwner=networkLease().owner();
  const bool powerHeavy=powerProtected||(powerOwner!=NetworkOwner::None&&powerOwner!=NetworkOwner::Ntfy);
  bool powerValid=rtcLink.batteryKnown();uint16_t powerMv=rtcLink.batteryMv();uint32_t powerSample=uint32_t(rtcLink.batteryObservationAtMs());
#ifdef MATEJA_BATTERY_DIAGNOSTIC
  if(batterySimulated){powerValid=batterySimMv!=0;powerMv=batterySimMv;powerSample=powerNow/5000U;}
#endif
  const auto previousPowerMode=batterySaver.mode();
  batterySaver.observe(powerNow,powerValid,powerMv,powerSample,uint16_t(brightness.effectiveValue())|(powerHeavy?0x100U:0)|(ntfyClient.paused()?0x200U:0)|(clockTime.wifiConnected()?0x400U:0));
  if(previousPowerMode!=batterySaver.mode()&&batterySaver.mode()==powersaver::Mode::Normal)anniversaryNextPollMs=powerNow;
  if(powerProtected)batterySaver.activity(powerNow);
  brightness.setPowerPercent(batterySaver.brightnessPercent(powerNow,powerProtected));
  if(brightness.batteryBlanked()&&(batterySaver.mode()!=powersaver::Mode::Critical||powerProtected)){
    brightness.wakeScreen();if(screenMode==ScreenMode::Home)homeScreen.refresh();
  }
  if(batterySaver.blankHome(powerNow,screenMode==ScreenMode::Home&&!powerProtected&&!touchIsStable))brightness.blankForBattery();
  rtcLink.diagnosticSnapshot(clockTime.wifiConnected(),sdIsMounted,uint8_t(alarmService.state()),uint8_t(batterySaver.mode()),brightness.effectiveValue());

  const bool previewPreempt=ringing||alarmAudio.isPlaying()||setupPortal.active()||realAnniversaryTakesPriority()||(otaService&&otaService->needsNetworkExclusivity());
  if((anniversaryPreview.active()||anniversaryPreview.waiting())&&(previewPreempt||anniversaryPreview.expired(millis()))){
    const bool visible=anniversaryPreview.active();anniversaryPreview.cancel();if(visible&&!ringing)showHome();
  }
  updateOtaTransferScreen(ringing||setupPortal.active()||foregroundVisible);
  const bool otaUi=screenMode==ScreenMode::OtaTransfer;
  if (!ringing&&!foregroundVisible&&!otaUi) updateMessagePopup();
  const TimeService::Snapshot& anniversaryNow = clockTime.snapshot();
  if (!ringing && !foregroundVisible && !otaUi && !setupPortal.active() && !browsingMemories() &&
      anniversaryStateReady && anniversaryNow.valid) {
    const anniversary::Date localDate = anniversary::fromLocalSnapshot(
        true, anniversaryNow.year, anniversaryNow.month, anniversaryNow.day,
        anniversaryNow.hour, anniversaryNow.minute);
    const int currentMonthKey=anniversary::monthKey(localDate);
    bool monthReady=true;
    if (anniversary::anniversaryDue(anniversaryState.relationshipDate(), localDate,
                                    anniversaryState.monthKey())) {
      monthReady=static_cast<int32_t>(millis()-anniversaryNextAttemptMs)>=0 &&
          anniversaryState.ensureMonth(currentMonthKey);
      if(!monthReady && static_cast<int32_t>(millis()-anniversaryNextAttemptMs)>=0)
        anniversaryNextAttemptMs=millis()+anniversary::kInvitationRetryMs;
    }
    if(monthReady&&currentMonthKey>=anniversaryState.monthKey()&&anniversaryState.pending()&&
       static_cast<int32_t>(millis()-anniversaryNextAttemptMs)>=0){
      const bool localReady=anniversaryState.completeLocal(anniversaryState.monthKey(),!clockTime.wifiConnected()||!immichSync||immichSync->terminalStorageFault());
      if(localReady){anniversaryNextAttemptMs=millis()+anniversary::kInvitationRetryMs;
        if(clockTime.wifiConnected()&&immichSync&&!immichSync->active()&&!immichSync->pending()&&!immichSync->terminalStorageFault())immichSync->requestSync(ImmichSyncService::RequestReason::kInvitationRefresh);
      }else if(!clockTime.wifiConnected()||!immichSync)anniversaryNextAttemptMs=millis()+anniversary::kInvitationRetryMs;
    }
    if (monthReady && currentMonthKey>=anniversaryState.monthKey() &&
        anniversaryState.pending() && immichSync != nullptr &&
        !immichSync->terminalStorageFault() &&
        static_cast<int32_t>(millis() - anniversaryNextAttemptMs) >= 0 &&
        !immichSync->active() && !immichSync->pending()) {
      immichSync->requestSync(ImmichSyncService::RequestReason::kAnniversary);
      anniversaryNextAttemptMs = millis() + anniversary::kInvitationRetryMs;
    }
  }
  OtaService::Conditions otaConditions;
  otaConditions.wifiConnected = clockTime.wifiConnected();
  otaConditions.timeValid = clockTime.snapshot().valid;
  otaConditions.alarmActive =
      alarmService.state() != alarmclock::AlarmState::Armed;
  otaConditions.alarmAudioPlaying = alarmAudio.isPlaying() || soundPreviewRequest.pending();
  otaConditions.rebootSafe =
      !otaConditions.alarmActive && !otaConditions.alarmAudioPlaying &&
      minutesUntilNextScheduledAlarm() > kOtaAlarmSafetyMinutes;
  // Normal/disabled operation pays only a minute cadence branch. While an
  // automatic job owns the shared OTA pipeline, re-evaluate every loop.
  static uint32_t autoPollAt=0;
  const bool autoPollDue=otaService&&int32_t(powerNow-autoPollAt)>=0;
  if(autoPollDue)autoPollAt=powerNow+60000;
  if(otaService&&(autoPollDue||otaService->automaticTransferActive())){
    const auto autoOwner=networkLease().owner();
    const auto& autoTime=clockTime.snapshot();
    otaConditions.autoSafe=autoota::safe(autoTime.valid&&rtcLink.rtcValid(),otaConditions.wifiConnected,
        rtcLink.batteryKnown()&&batterySaver.valid()&&home::batteryPercentFromMv(rtcLink.batteryMv())>=50,
        batterySaver.percent(),unsigned(autoTime.hour),minutesUntilNextScheduledAlarm())&&
        !otaConditions.alarmActive&&!otaConditions.alarmAudioPlaying&&!setupPortal.active()&&setupPortal.stationRestored()&&
        sdIsMounted&&storage::healthy()&&!foregroundVisible&&!monthlySyncActive()&&!browsingMemories()&&!messagePopup.active()&&!anniversaryPreview.active()&&!anniversaryPreview.waiting()&&
        (screenMode==ScreenMode::Home||screenMode==ScreenMode::OtaTransfer)&&
        (autoOwner==NetworkOwner::None||autoOwner==NetworkOwner::Ntfy||autoOwner==NetworkOwner::Ota)&&
        (!immichSync||(!immichSync->active()&&!immichSync->pending()&&immichSync->processingQuiescent()));
  }
  if (otaService&&!foregroundVisible)
    otaService->tickPortalRequest(otaConditions, setupPortal.stationRestored());
  if(autoPollDue&&otaConditions.autoSafe&&screenMode==ScreenMode::Home&&!touchIsStable&&batterySaver.idle(powerNow)&&
      !realAnniversaryTakesPriority()&&!PortalServices::backgroundDemand(true)&&
      ntfyClient.canParkForOptionalMaintenance()&&!ntfyClient.ackBusy()&&messageService.firstPendingAckIndex()<0)
    otaService->requestAutoCheck(uint32_t(clockTime.snapshot().epochSeconds));
  const bool otaExclusive = otaService != nullptr &&
      (otaService->needsNetworkExclusivity() || (otaUi&&otatransfer::running(otaService->transferProgress().stage)));
  static bool soundIndexOtaWasActive=false;
  if(otaExclusive&&!soundIndexOtaWasActive)alarmAudio.pauseSoundIndex(true);
  soundIndexOtaWasActive=otaExclusive;
  measuringOta = otaExclusive;
  ImmichSyncService::Conditions immichConditions;
  immichConditions.browsing = browsingMemories();
  immichConditions.invitationVisible = screenMode == ScreenMode::AnniversaryInvitation &&
                                      !brightness.screenBlanked();
  immichConditions.wifiConnected = clockTime.wifiConnected();
  immichConditions.sdMounted = sdIsMounted;
  immichConditions.otaClear = !otaExclusive && !setupPortal.active() && !foregroundVisible;
  immichConditions.resetClear = true;
  immichConditions.alarmArmed =
      alarmService.state() == alarmclock::AlarmState::Armed;
  immichConditions.alarmAudio = alarmAudio.isPlaying() || soundPreviewRequest.pending();
  immichConditions.minutesUntilAlarm = minutesUntilNextScheduledAlarm();
  immichConditions.abortNow = !immichConditions.alarmArmed ||
                              immichConditions.alarmAudio;
  #if defined(MATEJA_WORKER_DIAGNOSTIC_MODE)
  const bool immichCanStart = false;
  #else
  const bool immichCanStart = immichSync != nullptr && immichSync->pending() &&
      !otaExclusive && immichsync::safeToSync(immichConditions);
  #endif
  // A requested worker may need to allocate its task stack in this same loop.
  // Release NTFY's TLS buffers before ImmichSyncService attempts that
  // allocation; the normal consolidated evaluation below keeps it paused for
  // the rest of processing and resumes it on every terminal path.
  const bool immichDemand = immichSync != nullptr &&
      (immichCanStart || immichSync->needsProcessingMemoryExclusivity() ||
       immichSync->ownsNetwork() ||
       (immichSync->pending() && immichsync::safeToSync(immichConditions)));
  const bool localSyncUiSafe=!ringing&&!setupPortal.active()&&!otaExclusive&&!immichDemand&&!browsingMemories()&&(brightness.screenBlanked()||screenMode==ScreenMode::Home||screenMode==ScreenMode::LocalUpload)&&(!touchIsStable||screenMode==ScreenMode::LocalUpload)&&
      !alarmAudio.isPlaying()&&!soundPreviewRequest.pending()&&alarmService.state()==alarmclock::AlarmState::Armed&&(explicitForeground||minutesUntilNextScheduledAlarm()>15);
  if(!localSyncUiSafe&&(foregroundUpload||ringing||alarmAudio.isPlaying()||setupPortal.active()))PortalServices::cancelUploadBatch();
  const bool powerSyncAllowed=foregroundUpload||networkLease().owner()==NetworkOwner::LocalMemory||batterySaver.backgroundMayStart(powerNow);
  const bool localSyncAllowed=localSyncUiSafe&&!foregroundProgress.summary&&setupPortal.stationRestored()&&clockTime.wifiConnected()&&clockTime.snapshot().valid&&powerSyncAllowed;
  const bool localSyncDemand=foregroundUpload||PortalServices::backgroundDemand(localSyncAllowed);
  if (immichDemand || otaExclusive || setupPortal.active() || localSyncDemand) {
    ntfyClient.setPaused(true);
  }
  // setPaused is a request, not synchronous destruction. Do not enter another
  // memory-heavy operation until the owner has actually returned its TLS heap.
  if (immichSync != nullptr && ntfyClient.quiescent()) {
    immichSync->update(immichConditions, otaExclusive);
  }
  const bool workerQuiescent = immichSync == nullptr ||
                               immichSync->processingQuiescent();
  // Finish delivery of the last old-channel mailbox before allowing a change.
  if (setupPortal.active() && ntfyClient.parked() && !ringing &&
      networkLease().owner() == NetworkOwner::None)
    ntfyClient.update(false, true);
  const bool powerSyncWasRunning=networkLease().owner()==NetworkOwner::LocalMemory;
  PortalServices::backgroundTick(clockTime,localSyncAllowed,ntfyClient.parked()&&ntfyClient.quiescent());
  if(!powerSyncWasRunning&&networkLease().owner()==NetworkOwner::LocalMemory)batterySaver.backgroundStarted(millis());
  const bool setupReady = !otaExclusive && workerQuiescent && ntfyClient.quiescent() &&
      ntfyClient.parked() &&
      (!immichSync || !immichSync->ownsNetwork()) &&
      networkLease().owner() == NetworkOwner::None;
  if (setupPortal.update(setupReady, ringing || alarmAudio.isPlaying(), clockTime,
                         photos.count(), display, unicodeText) && !ringing) {
    if(setupPortal.takeAnniversaryPreview())anniversaryPreview.request(millis());
    const auto p=PortalServices::uploadBatchProgress();if(p.active||p.summary){screenMode=ScreenMode::LocalUpload;volumeOverlayVisible=volumeOverlayDirty=false;if(p.active)drawLocalUpload(p,true);else drawLocalUploadSummary(p);}else if(otaService&&otatransfer::running(otaService->transferProgress().stage))startOtaTransferScreen(otaService->transferProgress());else showHome();
  }
  if(!ringing&&screenMode==ScreenMode::LocalUpload){const auto p=PortalServices::uploadBatchProgress();static uint32_t lastDraw=0;static localupload::Progress last{};if(!p.active&&!p.summary)showHome();else if(p.summary){if(!brightness.screenBlanked()&&(!last.summary||last.reason!=p.reason||last.detail!=p.detail||last.completed!=p.completed||last.total!=p.total)){last=p;drawLocalUploadSummary(p);}}else if(!brightness.screenBlanked()&&millis()-lastDraw>=250&&(last.summary||p.completed!=last.completed||p.item!=last.item||p.attempt!=last.attempt||p.total!=last.total||p.stage!=last.stage||localupload::percentage(p.uploaded,p.bytes)!=localupload::percentage(last.uploaded,last.bytes))){last=p;lastDraw=millis();drawLocalUpload(p,false);}}
  if (ringing) {
    // Let existing owners cancel, but don't start photo/UI/background work.
    if (otaService != nullptr) {
      if (otaExclusive && workerQuiescent && ntfyClient.quiescent()) {
        otaService->update(otaConditions);
      } else {
        otaService->updateLocalHealth();
      }
    }
    batterySaver.ntfyAllowed(millis(),false); // ringing returns before the normal window update
    ntfyClient.update(clockTime.wifiConnected(), false);
    const auto& now = clockTime.snapshot();
    if (volumeOverlayVisible) {
      if (millis() - volumeOverlayStartMs >= 1500) dismissVolumeOverlay();
    } else {
      ringingScreen.refreshCurrentTime(now.valid, now.hour, now.minute);
    }
    delay(2);
    return;
  }
  if (immichSync != nullptr &&
      immichSync->completion().sequence != anniversaryCompletionSequence) {
    anniversaryCompletionSequence = immichSync->completion().sequence;
    const ImmichSyncService::Completion& result = immichSync->completion();
    bool completionIdsConsumed = true;
    if (anniversaryStateReady && result.success &&
        (result.reason == ImmichSyncService::RequestReason::kAnniversary ||
         result.reason == ImmichSyncService::RequestReason::kInvitationRefresh)) {
      const char* ids[immichsync::kMaxAssets];
      for (uint16_t i = 0; i < result.newCount; ++i) {
        ids[i] = immichSync->newAssetId(i);
      }
      const uint32_t started = millis();
      completionIdsConsumed = anniversaryState.completeSync(
          anniversaryState.monthKey(), ids, result.newCount);
      DIAG_PRINTF("[PHOTO_SYNC] anniversary saved=%u ms=%u\n",
                    unsigned(completionIdsConsumed), unsigned(millis() - started));
      if (!brightness.screenBlanked() && (screenMode == ScreenMode::AnniversarySync ||
                                         screenMode == ScreenMode::AnniversaryInvitation)) {
        if (anniversaryState.invitationReady()) drawAnniversaryInvitation();
        else showHome();
      }
    } else if (screenMode == ScreenMode::AnniversarySync &&
               !brightness.screenBlanked()) {
      if (anniversaryStateReady && anniversaryState.invitationReady())
        drawAnniversaryInvitation();
      else
        showHome();
    }
    if ((!result.success || !completionIdsConsumed) &&
        result.reason == ImmichSyncService::RequestReason::kAnniversary) {
      if(anniversaryStateReady&&anniversaryState.pending())anniversaryState.completeLocal(anniversaryState.monthKey(),true);
      anniversaryNextAttemptMs = millis() + anniversary::kInvitationRetryMs;
    }
    if (result.reason == ImmichSyncService::RequestReason::kInvitationRefresh) {
      anniversaryNextPollMs = millis() + batterySaver.optionalInterval(result.success && completionIdsConsumed
          ? anniversary::kInvitationPollMs : anniversary::kInvitationRetryMs);
    }
    if (completionIdsConsumed) immichSync->releaseCompletionIds();
  }
  const auto afterPortalProgress=PortalServices::uploadBatchProgress();
  const bool foregroundAfterPortal=afterPortalProgress.active||afterPortalProgress.summary;
  if (otaService != nullptr) {
    const bool immichReleased = immichSync == nullptr ||
        (!immichSync->ownsNetwork() && !immichSync->needsProcessingMemoryExclusivity());
    if (!setupPortal.active() && (!foregroundAfterPortal||otaExclusive) && (!otaExclusive || (workerQuiescent && immichReleased)) &&
        ntfyClient.quiescent()) {
      otaService->update(otaConditions);
    } else {
      // OTA rollback/first-boot health is local and must never await networking.
      otaService->updateLocalHealth();
    }
  }
  updateOtaTransferScreen(ringing||setupPortal.active()||foregroundAfterPortal);
  const bool networkExclusive = otaService != nullptr &&
      otaService->needsNetworkExclusivity();
  // A single, stable evaluation per loop. NTFY stays down while OTA/Immich own
  // the network OR the alarm is sounding (TLS otherwise holds heap the decoder
  // needs to open the WAV).
  const bool melodyGrace=soundSelectionGrace.active(millis(),
      screenMode==ScreenMode::LocalSound&&!brightness.screenBlanked()&&!soundSettingsScreen.catalogVisible());
  const bool ntfySafetyPaused =
  #if defined(MATEJA_WORKER_DIAGNOSTIC_MODE)
      !diagnosticNtfyAuthorized ||
  #endif
      setupPortal.active() || foregroundAfterPortal || otaExclusive || immichDemand || networkExclusive || localSyncDemand ||
      ntfyowner::alarmGuard(clockTime.snapshot().valid,
          alarmService.state()!=alarmclock::AlarmState::Armed,minutesUntilNextScheduledAlarm()) ||
      (immichSync != nullptr && (immichSync->ownsNetwork() ||
                                  immichSync->needsProcessingMemoryExclusivity() ||
                                  (immichSync->maintenanceIsolation()
  #if defined(MATEJA_WORKER_DIAGNOSTIC_MODE)
                                   && !diagnosticNtfyAuthorized
  #endif
                                  ))) ||
      alarmAudio.isPlaying() || soundPreviewRequest.pending() || melodyGrace;
  // Never create a long intentional receive gap when the legacy subscriber
  // has neither checkpoint nor routing-generation anchor: since=latest
  // would otherwise discard notices sent while parked.
  const bool ntfyPowerAnchor=ntfyClient.hasCatchupAnchor();
  const bool ntfyPowerAllowed=batterySaver.ntfyAllowed(millis(),!ntfySafetyPaused&&clockTime.wifiConnected()&&ntfyPowerAnchor)||!ntfyPowerAnchor;
  ntfyClient.setPaused(ntfySafetyPaused||!ntfyPowerAllowed);
  ntfyClient.update(clockTime.wifiConnected(),!alarmAudio.isPlaying() &&
      !soundPreviewRequest.pending() && !melodyGrace &&
      alarmService.state()==alarmclock::AlarmState::Armed &&
      !setupPortal.active() && !foregroundAfterPortal && !otaExclusive && !networkExclusive && !localSyncDemand &&
      (immichSync==nullptr || (!immichSync->ownsNetwork() &&
                               !immichSync->needsProcessingMemoryExclusivity())));
  anniversary::PollConditions pollConditions;
  pollConditions.invitationVisible =
      screenMode == ScreenMode::AnniversaryInvitation;
  pollConditions.screenAwake = !brightness.screenBlanked();
  pollConditions.galleryCompleted = anniversaryState.viewed();
  pollConditions.syncActive = immichSync != nullptr && immichSync->active();
  if (anniversaryStateReady && immichSync != nullptr &&
      anniversary::shouldPollInvitation(pollConditions, millis(),
                                         anniversaryNextPollMs)) {
    if (immichSync->requestSync(
            ImmichSyncService::RequestReason::kInvitationRefresh)) {
      anniversaryNextPollMs = millis() + batterySaver.optionalInterval(anniversary::kInvitationPollMs);
    } else {
      anniversaryNextPollMs = millis() + batterySaver.optionalInterval(anniversary::kInvitationRetryMs);
    }
  }
  if (screenMode == ScreenMode::AnniversaryOpening && !brightness.screenBlanked() &&
      (!immichSync || immichSync->galleryDecoderAvailable())) {
    // Let a cancelled HTTPS request unwind on its worker. Read only the
    // committed generation; retry lock contention on the next loop turn.
    SdArbiter::Guard sd(0);
    if (sd) {
      if (anniversaryState.prepareGallery()) showAnniversaryGallery();
      else galleryError();
    }
  }
  if (!setupPortal.active() && !foregroundAfterPortal && screenMode!=ScreenMode::OtaTransfer && monthlySyncActive() && !brightness.screenBlanked()) {
    if (screenMode != ScreenMode::AnniversarySync ||
        anniversaryProgressIndex != immichSync->progressAssetIndex() ||
        anniversaryProgressStage != immichSync->workerState()) {
      drawAnniversarySync();
      anniversaryProgressIndex = immichSync->progressAssetIndex();
      anniversaryProgressStage = immichSync->workerState();
    }
  }
  if(anniversaryPreview.waiting()&&!foregroundAfterPortal&&!networkExclusive&&!immichDemand&&!localSyncDemand&&!setupPortal.active()&&setupPortal.stationRestored()&&workerQuiescent&&screenMode==ScreenMode::Home&&!brightness.screenBlanked()&&sdIsMounted&&alarmService.state()==alarmclock::AlarmState::Armed&&!alarmAudio.isPlaying()&&!soundPreviewRequest.pending()&&minutesUntilNextScheduledAlarm()>2&&!realAnniversaryTakesPriority()&&(!immichSync||(!immichSync->active()&&!immichSync->pending()&&immichSync->galleryDecoderAvailable()))&&networkLease().owner()!=NetworkOwner::LocalMemory){
    if(anniversaryPreview.start(millis(),true,localmem::galleryCount(true)))drawAnniversaryPreviewInvitation();
  }
  // A transient store/SD failure must not discard the latest live setting.
  // Retry at the original debounce interval, only outside competing work and
  // near-alarm windows; never perform persistence while preview/audio uses SD.
  alarmAudio.serviceSoundIndex(sdIsMounted&&localSoundSafe()&&!networkExclusive&&!otaExclusive&&!immichDemand&&!localSyncDemand&&!foregroundAfterPortal&&!alarmAudio.isPlaying());
  const bool settingsPersistenceSafe=sdIsMounted && !otaExclusive && !networkExclusive && !localSyncDemand && !foregroundAfterPortal &&
      !immichDemand && workerQuiescent && !touchIsStable &&
      alarmService.state()==alarmclock::AlarmState::Armed &&
      minutesUntilNextScheduledAlarm()>2 && !alarmAudio.isPlaying() &&
      !soundPreviewActive();
  if (brightnessPending && settingsPersistenceSafe && millis()-brightnessChangedAt>=3000) {
    if(storage::healthy() && storage::saveBrightness(brightness.value()))
      brightnessPending=false;
    else {
      brightnessChangedAt=millis();
      DIAG_PRINTLN("[STORE] display save deferred");
    }
  }
  if (sdIsMounted && !otaExclusive && !networkExclusive && !immichDemand && !localSyncDemand && !foregroundAfterPortal && workerQuiescent &&
      alarmService.state()==alarmclock::AlarmState::Armed &&
      minutesUntilNextScheduledAlarm()>2 && clockTime.snapshot().valid &&
      !alarmAudio.isPlaying() && !touchIsStable) storage::backupTick();
  // Persist volume only after it has been stable for a while.
  if (
#if defined(MATEJA_NTFY_ARCH_BENCHMARK) || defined(MATEJA_NTFY_OWNER_DIAGNOSTIC)
      false &&
#endif
      volumePersistPending && settingsPersistenceSafe &&
      millis() - volumeChangedAtMs >= kVolumeStablePersistMs) {
    // An explicit successful alarm Save may already have persisted the dial.
    if(alarmService.config().volume==lastVolume ||
       (storage::healthy() && alarmService.setVolume(lastVolume))) {
      volumePersistPending=false;
      Serial.printf("[VOLUME] persisted=%u\n", static_cast<unsigned>(lastVolume));
    } else {
      volumeChangedAtMs=millis();
      Serial.println("[VOLUME] save deferred");
    }
  }

  // Dismiss volume overlay after timeout.
  if (volumeOverlayVisible &&
      static_cast<uint32_t>(millis() - volumeOverlayStartMs) >= 1500) {
    dismissVolumeOverlay();
  }

  const uint32_t now = millis();
  if(screenMode==ScreenMode::LocalSound && !brightness.screenBlanked() && !alarmAudio.previewActive() && now-soundSettingsDrawAt>=200) {
    const char* status=otaService?otaService->status():"";
    const size_t count=otaService?otaService->catalogCount():0;
    const int freshness=otaService?static_cast<int>(otaService->catalogFreshness()):-1;
    const bool networkChanged=strcmp(status,localSoundLastState)||count!=localSoundLastCatalogCount||freshness!=localSoundLastFreshness;
    static uint32_t lastSoundIndexGeneration=0;
    const bool indexChanged=lastSoundIndexGeneration!=alarmAudio.soundIndexGeneration();
    lastSoundIndexGeneration=alarmAudio.soundIndexGeneration();
    if(indexChanged || networkChanged || strcmp(localSoundNetworkHint(),localSoundLastHint) || soundPreviewActive()!=localSoundLastPreview || soundPreviewFailed()!=localSoundLastPreviewFailure) {
      if((indexChanged||networkChanged)&&(!otaService||!otaService->needsNetworkExclusivity())&&!alarmAudio.isPlaying()) {
        if(soundSettingsScreen.catalogVisible())refreshLocalSoundCatalogMarkers();
        else refreshLocalSoundInstalled();
      }
      drawLocalSound();
    }
  }
  if(screenMode==ScreenMode::LocalOta && !brightness.screenBlanked() && now-localOtaDrawAt>=1500) {
    localOtaDrawAt=now;localSettingsScreens.drawOta(MATEJA_CLOCK_VERSION,otaService?otaService->status():"",otaService?otaService->available():"",otaService&&otaService->canQueuePortalRequest(),localOtaError);
  }
  if (screenMode == ScreenMode::Settings && !brightness.screenBlanked()) {
    setupPortal.updateBattery(display, unicodeText, home::batteryPercentFromMv(rtcLink.batteryMv()));
    setupPortal.updateClockStatus(display,unicodeText,clockTime.snapshot().valid,rtcLink.rtcValid());
  }
  if (screenMode == ScreenMode::Home && !networkExclusive && !monthlySyncActive() &&
      home::allowHomeDraw(brightness.screenBlanked())) {
    static bool previouslyHealthy = true;
    if (previouslyHealthy && !storage::healthy()) homeScreen.refreshAlarm();
    previouslyHealthy = storage::healthy();
    if (photoStartResult == PhotoService::StartResult::kReady &&
        now - lastPhotoChangeAt >= kSlideshowIntervalMs) {
      markPhotoChanged();
      photoRenderedSinceDispatch = true;
      homeScreen.randomPhoto();
    } else if (minuteChanged ||
               (!brightness.screenBlanked() && !volumeOverlayVisible &&
                homeScreen.wifiIndicatorChanged())) {
      photoRenderedSinceDispatch = photoStartResult == PhotoService::StartResult::kReady;
      homeScreen.refresh();
    }
    if (messagePopup.active() && !brightness.screenBlanked() && !volumeOverlayVisible)
      messagePopup.draw(homeScreen.renderRevision());
  }
  delay(2);
}
