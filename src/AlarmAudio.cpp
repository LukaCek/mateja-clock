#include "AlarmAudio.h"
#include "DiagnosticLog.h"

#include <SD.h>
#include <driver/i2s.h>
#include <esp_heap_caps.h>
#if defined(MATEJA_TINY_PCM_WAV)
#include <esp_wifi.h>
#endif

#include <cstring>
#include <cstdio>

#include "SdArbiter.h"
#include "SoundLogic.h"
#include "hardware_pins.h"
#include "NtfyOwnerPolicy.h"

namespace {

constexpr char kAlarmPath[] = "/clock/audio/alarm.wav";
constexpr uint8_t kToneChannel = 0;
constexpr uint32_t kSdWaitMs = 0;
#if defined(MATEJA_TINY_PCM_WAV)
// Only the validated built-in DAC WAV path gets this candidate mitigation.
// No Wi-Fi radio disconnect, no credential changes, no deliberate alarm delay.
struct AudioWifiDriver {
  bool connected() {
    wifi_ap_record_t record{};
    return esp_wifi_sta_get_ap_info(&record) == ESP_OK;
  }
  bool get(uint8_t& mode) {
    wifi_ps_type_t ps;
    if (esp_wifi_get_ps(&ps) != ESP_OK) return false;
    mode = static_cast<uint8_t>(ps);
    return true;
  }
  bool set(uint8_t mode) {
    return esp_wifi_set_ps(static_cast<wifi_ps_type_t>(mode)) == ESP_OK;
  }
};
static_assert(static_cast<uint8_t>(WIFI_PS_NONE) == AudioWifiSleepGuard::kNone,
              "Power-save mode mapping must match ESP-IDF");
#endif

const MelodyNote kLullaby[] = {
    {262, 380}, {262, 380}, {392, 380}, {392, 380},
    {440, 380}, {440, 380}, {392, 700}, {0, 200},
    {349, 380}, {349, 380}, {330, 380}, {330, 380},
    {294, 380}, {294, 380}, {262, 700},
};

#if defined(MATEJA_TINY_PCM_WAV) && defined(MATEJA_WORKER_DIAGNOSTIC_MODE)
void logTinyMemory(const char* phase) {
  multi_heap_info_t info{};
  heap_caps_get_info(&info, MALLOC_CAP_INTERNAL | MALLOC_CAP_DEFAULT);
  char line[320];
  const int n = std::snprintf(line, sizeof(line),
      "[TINY_WAV_MEM] phase=%s free=%u largest=%u min_ever=%u allocated_blocks=%u "
      "free_blocks=%u dma_free=%u dma_largest=%u caps=0x1800\n",
      phase, unsigned(info.total_free_bytes), unsigned(info.largest_free_block),
      unsigned(info.minimum_free_bytes), unsigned(info.allocated_blocks),
      unsigned(info.free_blocks), unsigned(heap_caps_get_free_size(MALLOC_CAP_DMA)),
      unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_DMA)));
  // Avoid Print::printf's >64-byte heap allocation for instrumentation.
  if (n > 0) Serial.write(reinterpret_cast<const uint8_t*>(line),
      static_cast<size_t>(n) < sizeof(line) ? static_cast<size_t>(n) : sizeof(line)-1);
}
#else
void logTinyMemory(const char*) {}
#endif

#if !defined(MATEJA_TINY_PCM_WAV)
uint16_t readAudio16(const uint8_t* value) {
  return static_cast<uint16_t>(value[0]) |
         static_cast<uint16_t>(value[1]) << 8;
}

uint32_t readAudio32(const uint8_t* value) {
  return static_cast<uint32_t>(value[0]) |
         static_cast<uint32_t>(value[1]) << 8 |
         static_cast<uint32_t>(value[2]) << 16 |
         static_cast<uint32_t>(value[3]) << 24;
}

bool wavIsPlayable(const char* path) {
  File file = SD.open(path, FILE_READ);
  if (!file) {
    return false;
  }
  uint8_t riff[12];
  if (file.read(riff, sizeof(riff)) != sizeof(riff) ||
      memcmp(riff, "RIFF", 4) != 0 || memcmp(riff + 8, "WAVE", 4) != 0) {
    file.close();
    return false;
  }
  bool valid = false;
  while (file.available() >= 8) {
    uint8_t chunk[8];
    if (file.read(chunk, sizeof(chunk)) != sizeof(chunk)) {
      break;
    }
    const uint32_t size = readAudio32(chunk + 4);
    const uint32_t start = file.position();
    if (memcmp(chunk, "fmt ", 4) == 0 && size >= 16) {
      uint8_t details[16];
      if (file.read(details, sizeof(details)) != sizeof(details)) {
        break;
      }
      if (readAudio16(details) != 1 ||
          readAudio16(details + 2) != 1 || readAudio32(details + 4) != 22050 ||
          readAudio16(details + 14) != 16) {
        break;
      }
    } else if (memcmp(chunk, "data", 4) == 0) {
      valid = size > 0;
    }
    const uint32_t next = start + size + (size & 1U);
    if (next > file.size() || !file.seek(next)) {
      break;
    }
  }
  file.close();
  return valid;
}
#endif

}

bool AlarmAudio::begin() {
  // GPIO26 powers up as an input. The SC8002B input on this CYD variant is
  // otherwise left looking at that floating node until an alarm has first run.
  // Also sever any retained I2S-DAC routing before declaring normal idle.
  muteOutput();
  audio_.forceMono(true);
  setVolume(volume_);
  DIAG_PRINTLN("[ALARM_AUDIO] idle gpio=26 level=low dac=i2s_disabled");
  return true;
}

void AlarmAudio::start(uint8_t volume) {
  prepareStart(volume, millis());
  // WAV-first: attempt immediately, no preliminary melody. If the WAV cannot
  // even be connected, stay silent and let the uniform fallback deadline fire.
  if (!startExternal()) {
    fallbackReason_ = "wav_connect_failed";
    DIAG_PRINTLN("[ALARM_AUDIO] WAV unavailable; melody fallback pending");
  }
}

void AlarmAudio::startForWorkerCancellation(uint8_t volume,
                                            bool workerQuiescent,
                                            uint32_t recognizedAtMs) {
  prepareStart(volume, recognizedAtMs);
  if (workerQuiescent) {
    if (!startExternal()) {
      fallbackReason_ = "wav_connect_failed";
      DIAG_PRINTLN("[ALARM_AUDIO] WAV unavailable; melody fallback pending");
    }
    return;
  }

  // Worker busy: remain silent and wait for quiescence. The WAV is attempted
  // from the same recognition-based deadline budget; if the worker never
  // quiesces in time, the fallback deadline fires.
  fallbackReason_ = "wav_deferred_timeout";
  externalTakeoverPending_ = true;
}

bool AlarmAudio::tryDeferredExternal(bool workerQuiescent) {
  if (!playing_ || external_ || !externalTakeoverPending_ ||
      !workerQuiescent) {
    return false;
  }

  externalTakeoverPending_ = false;
  if (!startExternal()) {
    fallbackReason_ = "wav_connect_failed";
    DIAG_PRINTLN("[ALARM_AUDIO] deferred WAV unavailable; fallback pending");
    return false;
  }
  return true;
}

void AlarmAudio::prepareStart(uint8_t volume, uint32_t recognizedAtMs) {
  stopPreview();pauseSoundIndex();
  melodyPlayer_.stop();
  melodyActive_ = false;
  if (external_) {
    audio_.stopSong();
  }
  if (sdHeld_) {
    SdArbiter::give();
    sdHeld_ = false;
  }
  playing_ = false;
  external_ = false;
  externalTakeoverPending_ = false;
  firstAudibleStarted_ = false;
  wavStarted_ = false;
  wavProven_ = false;
  wavRestartAttempted_ = false;
  wavProvedAtMs_ = 0;
  wavLastFilePos_ = 0;
  wavDeadlineBaseMs_ = recognizedAtMs;
  audioPath_ = "";
  recognizedAtMs_ = recognizedAtMs;
  firstAudibleStartMs_ = 0;
  wavStartMs_ = 0;
  setVolume(volume);
  // Ensure PWM/DAC ownership from a previous path cannot leak into a new WAV.
  muteOutput();
#if defined(MATEJA_TINY_PCM_WAV)
  restoreWavWifiOverride();
#endif
  // Enable I2S's left internal-DAC route only for WAV playback.
#if !defined(MATEJA_TINY_PCM_WAV)
  i2s_set_dac_mode(I2S_DAC_CHANNEL_LEFT_EN);
#endif
  playing_ = true;
}

#if defined(MATEJA_TINY_PCM_WAV)
void AlarmAudio::acquireWavWifiOverride() {
  AudioWifiDriver driver;
  if (wifiSleepGuard_.acquire(driver) && wifiSleepGuard_.held()) {
    DIAG_PRINTLN("[ALARM_AUDIO_WIFI] modem sleep temporarily disabled");
  }
  // Network unavailable or set failed: continue the alarm unchanged.
}
void AlarmAudio::restoreWavWifiOverride() {
  if (!wifiSleepGuard_.held()) return;
  wifiRestoreAttemptMs_ = millis();
  AudioWifiDriver driver;
  if (wifiSleepGuard_.release(driver)) {
    DIAG_PRINTLN("[ALARM_AUDIO_WIFI] original modem sleep restored/released");
  } else {
    DIAG_PRINTLN("[ALARM_AUDIO_WIFI] restore pending; will retry while idle");
  }
}
#endif

namespace {
constexpr char kSoundSelection[]="/clock/audio/.sound-selection";
constexpr char kSoundPrevious[]="/clock/audio/.sound-selection.prev";
constexpr char kSoundTemporary[]="/clock/audio/.sound-selection.tmp";

bool validSoundFile(File& file) {
  uint8_t header[44];
  return file && !file.isDirectory() && file.size()<=soundlogic::kMaxBytes &&
      file.read(header,44)==44 && soundlogic::canonicalWav(header,file.size());
}
bool installedSound(const soundlogic::Choice& choice,char* path,size_t cap) {
  if(!soundlogic::path(choice.id,choice.version,path,cap)) return false;
  auto file=SD.open(path,FILE_READ);
  bool ok=validSoundFile(file); file.close(); return ok;
}
bool readSoundSelection(const char* path,soundlogic::Choice& out) {
  auto file=SD.open(path,FILE_READ); char data[64]{};
  if(!file || file.isDirectory() || !file.size() || file.size()>=sizeof(data)) {
    file.close(); return false;
  }
  size_t n=file.size();
  bool ok=file.read(reinterpret_cast<uint8_t*>(data),n)==n && !memchr(data,0,n);
  file.close();
  return ok && soundlogic::parseSelection(data,out);
}
bool writeSoundSelection(const soundlogic::Choice& choice) {
  char data[64]; if(!soundlogic::encodeSelection(choice,data,sizeof(data))) return false;
  SD.remove(kSoundTemporary);
  auto file=SD.open(kSoundTemporary,FILE_WRITE);
  if(!file) return false;
  bool written=file.write(reinterpret_cast<const uint8_t*>(data),strlen(data))==strlen(data);
  file.flush(); file.close();
  soundlogic::Choice checked;
  if(!written||!readSoundSelection(kSoundTemporary,checked)||
      strcmp(checked.id,choice.id)||strcmp(checked.version,choice.version)) {
    SD.remove(kSoundTemporary); return false;
  }
  // Existing valid current record becomes the rollback copy; preserve the
  // previous record when current is missing/corrupt after a power failure.
  soundlogic::Choice old;
  if (readSoundSelection(kSoundSelection,old)) {
    SD.remove(kSoundPrevious);
    if(!SD.rename(kSoundSelection,kSoundPrevious)) return false;
  } else if (SD.exists(kSoundSelection) && !SD.remove(kSoundSelection)) return false;
  if(!SD.rename(kSoundTemporary,kSoundSelection)||
     !readSoundSelection(kSoundSelection,checked)||
     strcmp(checked.id,choice.id)||strcmp(checked.version,choice.version)) {
    SD.remove(kSoundSelection);
    if(SD.exists(kSoundPrevious)) SD.rename(kSoundPrevious,kSoundSelection);
    SD.remove(kSoundTemporary); return false;
  }
  return true;
}
}

void AlarmAudio::setMediaAvailable(bool available) {
  pauseSoundIndex();soundIndex_.clear();
  mediaAvailable_=available;
  if (!available) stopPreview();
  if (!isPlaying()) loadSoundSelection();
}

void AlarmAudio::loadSoundSelection() {
  selectedSoundPath_[0]=0;
  selectedChoice_=soundlogic::Choice{};
  snprintf(selectedChoice_.id,sizeof(selectedChoice_.id),"default");
  if(!mediaAvailable_) return;
  SdArbiter::Guard guard;
  if(!guard.acquired()) return;
  soundlogic::Choice loaded;
  if(!readSoundSelection(kSoundSelection,loaded) &&
     !readSoundSelection(kSoundPrevious,loaded)) return;
  if(!strcmp(loaded.id,"default")) return;
  char path[96];
  // An installed selection whose file disappeared is not redirected to a
  // different version: it always falls back to the original alarm.
  if(!installedSound(loaded,path,sizeof(path))) return;
  selectedChoice_=loaded;
  snprintf(selectedSoundPath_,sizeof(selectedSoundPath_),"%s",path);
}

bool AlarmAudio::selectSound(const char* id,const char* version) {
  if(isPlaying() || !mediaAvailable_ || !id) return false;
  soundlogic::Choice choice;
  char path[96]{};
  bool def=!strcmp(id,"default");
  if(!def && (!soundlogic::validId(id)||!version||strlen(version)>=sizeof(choice.version))) return false;
  snprintf(choice.id,sizeof(choice.id),"%s",id);
  if(!def) snprintf(choice.version,sizeof(choice.version),"%s",version);
  SdArbiter::Guard guard;
  if(!guard.acquired() || (!def && !installedSound(choice,path,sizeof(path)))) return false;
  if(!writeSoundSelection(choice)) return false;
  selectedChoice_=choice;
  snprintf(selectedSoundPath_,sizeof(selectedSoundPath_),"%s",path);
  return true;
}

AlarmAudio::DeleteSoundResult AlarmAudio::deleteOwnSound(const char* id,const char* version){
  using R=DeleteSoundResult;
  if(isPlaying()||!mediaAvailable_||!soundlogic::ownUpload(id,version))return R::Rejected;
  soundlogic::Choice choice{};snprintf(choice.id,sizeof(choice.id),"%s",id);snprintf(choice.version,sizeof(choice.version),"%s",version);
  char path[96];if(!soundlogic::path(choice.id,choice.version,path,sizeof(path)))return R::Rejected;
  SdArbiter::Guard guard;if(!guard.acquired()||isPlaying())return R::Rejected;
  // Directory iteration and one exact mutation are serialized under the SD
  // arbiter. The prior index cannot retain an open directory during removal.
  if(soundDirectory_)soundDirectory_.close();
  if(!SD.exists(path)){soundIndex_.remove(choice);return R::Missing;}
  if(!installedSound(choice,path,sizeof(path)))return R::Rejected;
  soundlogic::Choice persisted{};const bool hasPersisted=readSoundSelection(kSoundSelection,persisted)||readSoundSelection(kSoundPrevious,persisted);
  const bool selected=(!strcmp(selectedChoice_.id,choice.id)&&!strcmp(selectedChoice_.version,choice.version))||
      (hasPersisted&&!strcmp(persisted.id,choice.id)&&!strcmp(persisted.version,choice.version));
  if(selected){
    // Never delete the active sound until the same normal selection record
    // is durably replaced and read back. The default retains WAV/fallback.
    soundlogic::Choice def{};snprintf(def.id,sizeof(def.id),"default");
    if(!writeSoundSelection(def))return R::SelectionFailed;
    selectedChoice_=def;selectedSoundPath_[0]=0;
  }
  if(!SD.remove(path)||SD.exists(path))return selected?R::RemoveFailedDefault:R::RemoveFailed;
  soundIndex_.remove(choice);return selected?R::RemovedSelected:R::Removed;
}

size_t AlarmAudio::listSounds(soundlogic::Choice* out,size_t capacity,bool& truncated) const {
  size_t total=0;auto n=listSoundsPage(out,capacity,0,total,truncated);truncated=truncated||total>capacity;return n;
}
size_t AlarmAudio::listSoundsPage(soundlogic::Choice* out,size_t capacity,size_t offset,size_t& total,bool& truncated) const {
  auto n=soundIndex_.page(out,capacity,offset,total,truncated);
  if(!mediaAvailable_)truncated=false;
  return n;
}
void AlarmAudio::pauseSoundIndex(bool rescan){
  SdArbiter::Guard guard;if(!guard.acquired())return;
  if(soundDirectory_)soundDirectory_.close();
  if(rescan&&soundIndex_.complete){soundIndex_.complete=false;soundIndex_.capped=false;++soundIndex_.generation;}
}
void AlarmAudio::serviceSoundIndex(bool allowed){
  if(!allowed||isPlaying()||!mediaAvailable_){if(soundDirectory_)pauseSoundIndex();return;}
  if(soundIndex_.complete||millis()-soundScanAt_<100)return;
  soundScanAt_=millis();SdArbiter::Guard guard;if(!guard.acquired())return;
  // One directory entry per service call, no mutex held between calls.
  if(!soundDirectory_){soundDirectory_=SD.open("/clock/audio",FILE_READ);if(!soundDirectory_||!soundDirectory_.isDirectory()){soundDirectory_.close();return;}return;}
  auto entry=soundDirectory_.openNextFile();
  if(!entry){soundDirectory_.close();soundIndex_.finish();return;}
  soundlogic::Choice c;if(soundlogic::parseFilename(entry.name(),c)&&validSoundFile(entry))soundIndex_.add(c);
  entry.close();if(soundIndex_.capped){soundDirectory_.close();soundIndex_.finish();}
}
void AlarmAudio::noteSavedSound(const char* id,const char* version){
  soundlogic::Choice c;snprintf(c.id,sizeof(c.id),"%s",id);snprintf(c.version,sizeof(c.version),"%s",version);
  if(soundlogic::validId(c.id))soundIndex_.add(c,true);
}

bool AlarmAudio::soundInstalled(const soundlogic::Choice& choice) const {
  if (isPlaying() || !mediaAvailable_) return false;
  SdArbiter::Guard guard;
  if (!guard.acquired()) return false;
  if (!strcmp(choice.id,"default") && !choice.version[0]) return SD.exists(kAlarmPath);
  char path[96];
  return installedSound(choice,path,sizeof(path));
}

bool AlarmAudio::startExternal() {
  if (!mediaAvailable_) return false;
  const char* path = selectedSoundPath_[0] ? selectedSoundPath_ : kAlarmPath;
#if defined(MATEJA_TINY_PCM_WAV) && defined(MATEJA_NTFY_OWNER_DIAGNOSTIC)
  if (diagnosticWavPath_ != nullptr) path = diagnosticWavPath_;
#endif
  logTinyMemory("before-start");
  const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_DEFAULT;
  const uint32_t free = heap_caps_get_free_size(caps);
  const uint32_t largest = heap_caps_get_largest_free_block(caps);
#if defined(MATEJA_TINY_PCM_WAV)
  const bool admitted = tinywav::admitsStartup(free, largest);
#else
  const bool admitted = ntfyowner::admitWavStartup(free,largest,inputBufferProvedRetained_);
#endif
  if (!admitted) {
    DIAG_PRINTF("[ALARM_AUDIO_MEMORY] WAV admission refused free=%lu largest=%lu retained_proof=%u caps=0x1800\n",
      (unsigned long)free,(unsigned long)largest,unsigned(inputBufferProvedRetained_));
    return false;
  }
  // Hold the SD arbiter for the whole playback, not just the connection, so
  // concurrent worker/sync/photo SD access cannot starve the audio library's
  // header and data reads. Recursive: the same-task restart path in update()
  // may take it again.
  if (!SdArbiter::take(kSdWaitMs)) {
    return false;
  }
#if defined(MATEJA_TINY_PCM_WAV)
  // Before the DAC is activated; do not make ring correctness depend on Wi-Fi.
  acquireWavWifiOverride();
#endif
  // The chosen file may have been damaged/removed since selection or boot.
  // Validate under the existing SD lease; if rejected or unplayable, attempt
  // the original WAV once before the normal delayed built-in fallback.
  auto connect = [&](const char* candidate) {
    if (candidate == selectedSoundPath_) {
      auto file=SD.open(candidate,FILE_READ);
      const bool valid=validSoundFile(file); file.close();
      if(!valid) return false;
    }
#if !defined(MATEJA_TINY_PCM_WAV)
    if(!SD.exists(candidate)||!wavIsPlayable(candidate)) return false;
#endif
    return audio_.connecttoFS(SD,candidate);
  };
  bool connected=connect(path);
  if(!connected && path==selectedSoundPath_) {
    audio_.stopSong();
    path=kAlarmPath;
    DIAG_PRINTLN("[ALARM_AUDIO] selected WAV failed; retrying default");
    connected=connect(path);
  }
  if (!connected) {
    SdArbiter::give();
    logTinyMemory("start-failed");
#if defined(MATEJA_TINY_PCM_WAV)
    restoreWavWifiOverride();
#endif
    return false;
  }
  sdHeld_ = true;
  logTinyMemory("after-start");

  external_ = true;
  externalTakeoverPending_ = false;
  wavStarted_ = true;
  wavStartMs_ = millis();
  wavProven_ = false;
  wavProvedAtMs_ = 0;
  wavLastFilePos_ = 0;
#if defined(MATEJA_TINY_PCM_WAV)
  sourceStatus_ = "tiny-pcm-wav-pdm4";
#else
  sourceStatus_ = "esp32-audioi2s-wav";
#endif
  fallbackReason_ = "none";
  Serial.printf("[ALARM_AUDIO] WAV connected path=%s volume=%u library=%u\n",
                path, static_cast<unsigned>(volume_),
                static_cast<unsigned>(libraryVolume()));
  return true;
}

bool AlarmAudio::startPreview(const soundlogic::Choice& choice, uint8_t volume) {
  stopPreview();pauseSoundIndex();
  previewFailed_ = false;
  const uint32_t now = millis();
  if (playing_ || !mediaAvailable_) { previewFailed_ = true; return false; }
  // Reject malformed drafts; never substitute default for a missing track.
  char path[96]{};
  const bool useDefault = !strcmp(choice.id, "default") && !choice.version[0];
  if (useDefault) snprintf(path, sizeof(path), "%s", kAlarmPath);
  else if (!soundlogic::path(choice.id, choice.version, path, sizeof(path))) {
    previewFailed_ = true;
    return false;
  }

  const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_DEFAULT;
  const uint32_t free = heap_caps_get_free_size(caps);
  const uint32_t largest = heap_caps_get_largest_free_block(caps);
#if defined(MATEJA_TINY_PCM_WAV)
  const bool admitted = tinywav::admitsStartup(free, largest);
#else
  const bool admitted = ntfyowner::admitWavStartup(free,largest,inputBufferProvedRetained_);
#endif
  if (!admitted || !SdArbiter::take(kSdWaitMs)) {
    previewFailed_ = true;
    return false;
  }
  sdHeld_ = true;
  preview_.start(now);
  // Installed tracks require canonical validation, the legacy default uses
  // the same decoder contract as normal alarms.
  bool valid = true;
  if (!useDefault) {
    auto file = SD.open(path, FILE_READ);
    valid = validSoundFile(file);
    file.close();
  }
#if !defined(MATEJA_TINY_PCM_WAV)
  valid = valid && SD.exists(path) && wavIsPlayable(path);
#endif
  if (!valid) {
    stopPreview();
    previewFailed_ = true;
    return false;
  }

  setVolume(volume);
  muteOutput();
#if defined(MATEJA_TINY_PCM_WAV)
  acquireWavWifiOverride();
#else
  i2s_set_dac_mode(I2S_DAC_CHANNEL_LEFT_EN);
#endif
  if (preview_.expired(millis()) || !audio_.connecttoFS(SD,path)) {
    stopPreview();
    previewFailed_ = true;
    return false;
  }
  if (preview_.expired(millis())) {
    stopPreview();
    previewFailed_ = true;
    return false;
  }
  DIAG_PRINTF("[SOUND_PREVIEW] started volume=%u limit_ms=%u\n",
                unsigned(volume_), unsigned(soundpreview::kPlaybackLimitMs));
  return true;
}

void AlarmAudio::stopPreview() {
  if (!preview_.active()) return;
  preview_.stop();
  audio_.stopSong();
  if (sdHeld_) {
    SdArbiter::give();
    sdHeld_ = false;
  }
  muteOutput();
#if defined(MATEJA_TINY_PCM_WAV)
  restoreWavWifiOverride();
#endif
  DIAG_PRINTLN("[SOUND_PREVIEW] stopped");
}

void AlarmAudio::setVolume(uint8_t volume) {
  volume_ = min<uint8_t>(volume, 100);
  audio_.setVolume(libraryVolume());
#if defined(MATEJA_TINY_PCM_WAV)
  audio_.setUiVolume(volume_);
#endif
}

void AlarmAudio::update() {
#if defined(MATEJA_TINY_PCM_WAV)
  // Restore retry is bounded to 1 Hz and only when the WAV is inactive.
  if (!external_ && !preview_.active() && wifiSleepGuard_.held() && millis() - wifiRestoreAttemptMs_ >= 1000U) {
    restoreWavWifiOverride();
  }
#endif
  if (preview_.active()) {
    if (preview_.expired(millis())) {
      stopPreview();
      return;
    }
    audio_.loop();
    if (!audio_.isRunning()) {
      // Tiny WAV loops its source; a premature terminal state is a fault.
      // Legacy readers may reach natural EOF. Never retry/fallback.
#if defined(MATEJA_TINY_PCM_WAV)
      previewFailed_ = true;
#else
      if (audio_.getFilePos() == 0) previewFailed_ = true;
#endif
      stopPreview();
    }
    return;
  }
  if (!playing_) {
    return;
  }
  const uint32_t now = millis();
  if (external_) {
    audio_.loop();
    if (!audio_.isRunning()) {
      const bool restart = wavProven_ && !wavRestartAttempted_;
      audio_.stopSong();
#if defined(MATEJA_TINY_PCM_WAV)
      restoreWavWifiOverride();
#endif
      if (sdHeld_) {
        SdArbiter::give();
        sdHeld_ = false;
      }
      external_ = false;
      wavProven_ = false;
      wavProvedAtMs_ = 0;
      audioPath_ = "";
      fallbackReason_ = "wav_stream_failed";
      // Only a previously working stream may earn one fresh recovery window.
      // Repeated failures must never push the fallback deadline forward again.
      if (restart) {
        wavRestartAttempted_ = true;
        wavDeadlineBaseMs_ = now;
        if (startExternal()) return;
      }
      if (now - wavDeadlineBaseMs_ >= kAlarmWavFallbackDelayMs) {
        playMelody("wav_stream_failed");
      }
      return;
    }
    if (!wavProven_) {
      // Legacy proof is playback-position based. Tiny backend reports only
      // bytes accepted by I2S: neither is physical/acoustic verification.
      // A connected-but-silent WAV
      // (library stuck "running" through repeated header read timeouts) is
      // never considered successful.
      const uint32_t pos = forcedWavFail_ ? 0u : audio_.getFilePos();
      wavLastFilePos_ = pos;
      if (pos > kProvePosBytes) {
        wavProven_ = true;
        inputBufferProvedRetained_ = true;
        wavProvedAtMs_ = now;
        audioPath_ = "wav";
        if (!firstAudibleStarted_) {
          firstAudibleStarted_ = true;
          firstAudibleStartMs_ = now;
        }
        DIAG_PRINTF("[ALARM_AUDIO] WAV proved pos=%u ms=%lu\n",
                      static_cast<unsigned>(pos),
                      static_cast<unsigned long>(recognitionToAudibleMs()));
      } else if (now - wavDeadlineBaseMs_ >= kAlarmWavFallbackDelayMs) {
        playMelody("wav_timeout");
        return;
      }
    }
    return;
  }

  // No external WAV active: either a hard connect failure or a worker-busy
  // deferred attempt. Both are silent and wait for the uniform fallback
  // deadline; the melody starts only at that deadline.
  if (!melodyActive_) {
    if (now - wavDeadlineBaseMs_ >= kAlarmWavFallbackDelayMs) {
      playMelody(fallbackReason_);
      return;
    }
    return;
  }
  melodyPlayer_.update();
}

void AlarmAudio::stop() {
  stopPreview();
  melodyPlayer_.stop();
  melodyActive_ = false;
  if (external_) {
    audio_.stopSong();
  }
  if (sdHeld_) {
    SdArbiter::give();
    sdHeld_ = false;
  }
  playing_ = false;
  external_ = false;
  externalTakeoverPending_ = false;
  wavProven_ = false;
  wavProvedAtMs_ = 0;
  muteOutput();
#if defined(MATEJA_TINY_PCM_WAV)
  restoreWavWifiOverride();
#endif
  sourceStatus_ = "stopped";
  logTinyMemory("after-stop");
}

bool AlarmAudio::isPlaying() const { return playing_ || preview_.active(); }
uint32_t AlarmAudio::additionalWavMemoryEstimate() const {
#if defined(MATEJA_TINY_PCM_WAV)
  return tinywav::kStartupEstimate; // DMA/file resources are per playback.
#else
  // The pinned library retains InBuff after stopSong(). Credit it only after
  // actual playback proof, not merely a nonzero size from a failed init().
  return ntfyowner::kAudioAncillaryEstimate +
      (inputBufferProvedRetained_ ? 0 : ntfyowner::kWavInputBytes);
#endif
}

bool AlarmAudio::usingExternalWav() const { return (playing_ && external_) || preview_.active(); }

bool AlarmAudio::externalTakeoverPending() const {
  return playing_ && externalTakeoverPending_;
}

void AlarmAudio::setForcedWavFail(bool forced) {
  if (forcedWavFail_ == forced) {
    return;
  }
  forcedWavFail_ = forced;
  // Loud so it is unmistakable in diagnostics that the test hook is live.
  Serial.printf("[ALARM_AUDIO] **** forced-wav-fail %s (wav will never prove) ****\n",
                forced ? "ON" : "OFF");
}

uint32_t AlarmAudio::wavProvedAtMs() const {
  return wavProven_ ? wavProvedAtMs_ : kTimeUnavailable;
}

uint32_t AlarmAudio::recognizedAtMs() const { return recognizedAtMs_; }

uint32_t AlarmAudio::firstAudibleStartMs() const {
  return firstAudibleStarted_ ? firstAudibleStartMs_ : kTimeUnavailable;
}

uint32_t AlarmAudio::wavStartMs() const {
  return wavStarted_ ? wavStartMs_ : kTimeUnavailable;
}

uint32_t AlarmAudio::recognitionToAudibleMs() const {
  return firstAudibleStarted_ ? firstAudibleStartMs_ - recognizedAtMs_
                              : kTimeUnavailable;
}

uint32_t AlarmAudio::recognitionToWavMs() const {
  return wavStarted_ ? wavStartMs_ - recognizedAtMs_ : kTimeUnavailable;
}

void AlarmAudio::printStatus() const {
#if defined(MATEJA_TINY_PCM_WAV)
  // Stack-only diagnostic text. Avoid heap allocations and never claim
  // accepted frames / driver events prove actual sound.
  char line[320];
  const uint32_t frames = audio_.outputFramesAccepted();
  int n = std::snprintf(line, sizeof(line),
      "[TINY_WAV] accepted_bytes=%lu max_service_gap_us=%lu acoustic_verified=no "
      "output_frames=%lu source_bytes=%lu rate=%lu coverage_overruns=%lu "
      "tx_done=%lu dma_errors=%lu tx_q_ovf=%lu queue_saturated_polls=%lu write_faults=%lu\n",
      (unsigned long)(frames > UINT32_MAX / 2 ? UINT32_MAX : frames * 2),
      (unsigned long)audio_.maxServiceGapUs(), (unsigned long)frames,
      (unsigned long)audio_.getFilePos(), (unsigned long)audio_.outputRate(),
      (unsigned long)audio_.coverageOverruns(), (unsigned long)audio_.dmaDoneEvents(),
      (unsigned long)audio_.dmaErrorEvents(), (unsigned long)audio_.txQueueOverflowEvents(),
      (unsigned long)audio_.eventQueueSaturatedPolls(), (unsigned long)audio_.writeFaults());
  if (n > 0) Serial.write(reinterpret_cast<const uint8_t*>(line),
      static_cast<size_t>(n) < sizeof(line) ? static_cast<size_t>(n) : sizeof(line)-1);
  const auto before = audio_.beforeStart(), started = audio_.afterStart();
  const auto low = audio_.minHeap(), stopped = audio_.afterStop();
  n = std::snprintf(line, sizeof(line),
      "[PDM_HEAP] before_free=%lu before_largest=%lu start_free=%lu start_largest=%lu "
      "sampled_min_free=%lu sampled_min_largest=%lu stop_free=%lu stop_largest=%lu\n",
      (unsigned long)before.free, (unsigned long)before.largest,
      (unsigned long)started.free, (unsigned long)started.largest,
      (unsigned long)low.free, (unsigned long)low.largest,
      (unsigned long)stopped.free, (unsigned long)stopped.largest);
  if (n > 0) Serial.write(reinterpret_cast<const uint8_t*>(line),
      static_cast<size_t>(n) < sizeof(line) ? static_cast<size_t>(n) : sizeof(line)-1);
#endif
  Serial.printf(
      "[ALARM_AUDIO] playing=%s source=%s audio_path=%s volume=%u library=%u "
      "path=%s fallback=%s pending=%s audible_ms=%lu wav_ms=%lu "
      "proved=%s forced_fail=%s gpio=26\n",
      playing_ ? "yes" : "no", sourceStatus_, audioPath_,
      static_cast<unsigned>(volume_), static_cast<unsigned>(libraryVolume()),
      selectedSoundPath_[0]?selectedSoundPath_:kAlarmPath, fallbackReason_, externalTakeoverPending_ ? "yes" : "no",
      static_cast<unsigned long>(recognitionToAudibleMs()),
      static_cast<unsigned long>(recognitionToWavMs()),
      wavProven_ ? "yes" : "no", forcedWavFail_ ? "yes" : "no");
}

void AlarmAudio::playMelody(const char* reason) {
  if (external_) {
    audio_.stopSong();
  }
  if (sdHeld_) {
    SdArbiter::give();
    sdHeld_ = false;
  }
  logTinyMemory("fallback-resources-released");
  external_ = false;
  externalTakeoverPending_ = false;
  wavProven_ = false;
  wavProvedAtMs_ = 0;
  melodyActive_ = true;
  audioPath_ = "fallback_after_wav_timeout";
  fallbackReason_ = reason;
  sourceStatus_ = "lullaby-melody";
  // PWM and the DAC cannot own GPIO26 concurrently. Stop all I2S/DAC drive
  // before the fallback attaches its LEDC output.
  muteOutput();
#if defined(MATEJA_TINY_PCM_WAV)
  restoreWavWifiOverride();
#endif
  melodyPlayer_.start(kLullaby,
                      static_cast<uint8_t>(sizeof(kLullaby) / sizeof(kLullaby[0])),
                      pins::kAudio, kToneChannel);
  if (!firstAudibleStarted_) {
    firstAudibleStarted_ = true;
    firstAudibleStartMs_ = millis();
  }
  DIAG_PRINTF("[ALARM_AUDIO] fallback melody reason=%s audible_ms=%lu\n",
                reason,
                static_cast<unsigned long>(recognitionToAudibleMs()));
}

void AlarmAudio::muteOutput() {
  // Stop/detach PWM first. ledcWriteTone(0) clears its duty to zero, so a
  // detach cannot strand the pin high. Channel zero is dedicated to alarm
  // melody in production firmware.
  ledcWriteTone(kToneChannel, 0);
  ledcDetachPin(pins::kAudio);
  // dacDisable only switches off the DAC pad; explicitly disable I2S DAC
  // routing too so a retained audio peripheral cannot re-drive GPIO26.
  i2s_set_dac_mode(I2S_DAC_CHANNEL_DISABLE);
  dacDisable(pins::kAudio);
  pinMode(pins::kAudio, OUTPUT);
  digitalWrite(pins::kAudio, LOW);
}

uint8_t AlarmAudio::libraryVolume() const {
  if (volume_ == 0) {
    return 0;
  }
  return static_cast<uint8_t>(1 + volume_ * 11U / 100U);
}
