#pragma once

#include <Arduino.h>
#if defined(MATEJA_TINY_PCM_WAV)
#include <AlarmWavBackend.h>
using AlarmWavBackend = tinywav::AlarmWavBackend;
#else
#include <Audio.h>
using AlarmWavBackend = Audio;
#endif

#include "MelodyPlayer.h"

class AlarmAudio {
 public:
  static constexpr uint32_t kFallbackThresholdMs = 0;
  static constexpr uint32_t kTimeUnavailable = UINT32_MAX;
  // WAV-first startup: /clock/audio/alarm.wav is attempted immediately and is
  // considered started only once it proves to be streaming (its playback
  // position advances past kProvePosBytes). If it has not proven within
  // kAlarmWavFallbackDelayMs of the applicable deadline base (alarm
  // recognition, or the moment a proven WAV is restarted after a drop), the
  // built-in melody begins as the delayed fallback. No melody is emitted before
  // that deadline, so a normally starting WAV has no preliminary beep.
  static constexpr uint32_t kProvePosBytes = 16384;
  static constexpr uint32_t kAlarmWavFallbackDelayMs = 10000;

  bool begin();
  void setMediaAvailable(bool available) { mediaAvailable_ = available; }
  void start(uint8_t volume);
  void startForWorkerCancellation(uint8_t volume, bool workerQuiescent,
                                  uint32_t recognizedAtMs);
  bool tryDeferredExternal(bool workerQuiescent);
  void setVolume(uint8_t volume);
  void update();
  void stop();
  bool isPlaying() const;
  uint32_t additionalWavMemoryEstimate() const;
  bool usingExternalWav() const;
  bool externalTakeoverPending() const;
  // Development/test hook: when enabled the WAV connects normally but can never
  // be proved (effective playback position stays below the proof threshold), so
  // the delayed-melody fallback is reproducible. Never clears on its own; use
  // setForcedWavFail(false) or reboot.
  void setForcedWavFail(bool forced);
#if defined(MATEJA_TINY_PCM_WAV) && defined(MATEJA_NTFY_OWNER_DIAGNOSTIC)
  void setDiagnosticWavPath(const char* path) { diagnosticWavPath_ = path; }
#endif
  // "wav", "fallback_after_wav_timeout", or "" while still inside the initial
  // silent WAV-attempt (or recovery) window.
  const char* audioPath() const { return audioPath_; }
  bool wavProved() const { return wavProven_; }
  uint32_t wavProvedAtMs() const;
  const char* sourceStatus() const { return sourceStatus_; }
  const char* fallbackReason() const { return fallbackReason_; }
  // Unavailable timestamps and elapsed values return kTimeUnavailable.
  // Elapsed values use wrap-safe unsigned millis() subtraction.
  uint32_t recognizedAtMs() const;
  uint32_t firstAudibleStartMs() const;
  uint32_t wavStartMs() const;
  uint32_t recognitionToAudibleMs() const;
  uint32_t recognitionToWavMs() const;
  void printStatus() const;
#ifdef MATEJA_BOUNDED_AUDIO_TEST
  bool startBench(uint8_t volume, uint32_t durationMs);
  void updateBench();
  void stopBench();
  bool benchActive() const { return benchActive_; }
#endif

 private:
  bool mediaAvailable_ = false;
#ifdef MATEJA_BOUNDED_AUDIO_TEST
  bool benchActive_ = false;
  uint8_t priorBenchVolume_ = 0;
  uint32_t benchStartedMs_ = 0, benchDurationMs_ = 0, benchLastStopMs_ = 0;
  bool benchHasStopped_ = false;
#endif
  void prepareStart(uint8_t volume, uint32_t recognizedAtMs);
  bool startExternal();
  // Start the built-in melody as the delayed fallback. This is the only place
  // the melody ever starts in the WAV-first design.
  void playMelody(const char* reason);
  // Put the shared DAC/PWM pin into a defined quiet state. This is deliberately
  // separate from logical alarm state so it can be used during boot and at
  // every audio-path handoff.
  void muteOutput();
  uint8_t libraryVolume() const;

  AlarmWavBackend audio_{true, I2S_DAC_CHANNEL_LEFT_EN};
  MelodyPlayer melodyPlayer_;
  const char* sourceStatus_ = "idle";
  const char* fallbackReason_ = "none";
  const char* audioPath_ = "";
  uint8_t volume_ = 65;
  bool playing_ = false;
  bool external_ = false;
  bool externalTakeoverPending_ = false;
  bool firstAudibleStarted_ = false;
  bool wavStarted_ = false;
  bool wavProven_ = false;
  bool wavRestartAttempted_ = false;
  bool inputBufferProvedRetained_ = false;
  bool melodyActive_ = false;
  bool forcedWavFail_ = false;
#if defined(MATEJA_TINY_PCM_WAV) && defined(MATEJA_NTFY_OWNER_DIAGNOSTIC)
  const char* diagnosticWavPath_ = nullptr;
#endif
  uint32_t wavLastFilePos_ = 0;
  // Start of the silent WAV/deferral window for the delayed-fallback rule:
  // alarm recognition, or the moment a proven WAV is restarted after a drop.
  uint32_t wavDeadlineBaseMs_ = 0;
  uint32_t wavProvedAtMs_ = 0;
  // Held across the entire external-WAV playback so worker/sync/photo SD work
  // cannot starve the audio library's reads. Released on stop/fallback.
  bool sdHeld_ = false;
  uint32_t recognizedAtMs_ = 0;
  uint32_t firstAudibleStartMs_ = 0;
  uint32_t wavStartMs_ = 0;
};
