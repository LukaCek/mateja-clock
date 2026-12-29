#pragma once

#include <cstdint>
#include <cstring>
#include <strings.h>

namespace setupportal {
constexpr uint32_t kTimeoutMs = 600000;
constexpr uint32_t kManualExtensionThresholdSeconds = 1800;
constexpr uint32_t kMediaGraceMs = 300000;
enum class Step { Idle, Wait, Start, Serve, Close };

// Main-loop owned. Only local touch or USB can enter Wait. Each authenticated
// explicit extension adds ten minutes below thirty remaining; polling never extends the session.
struct Session {
  uint32_t started = 0;
  uint32_t duration = kTimeoutMs;
  Step state = Step::Idle;
  bool mediaGrace = false, mediaDone = false, extensionUsed = false;
  uint32_t mediaDoneAt = 0;

  bool request(uint32_t now, bool ota, bool alarm) {
    if (state != Step::Idle || ota || alarm) return false;
    started = now;
    duration = kTimeoutMs;
    mediaGrace = mediaDone = extensionUsed = false;mediaDoneAt=0;
    state = Step::Wait;
    return true;
  }
  uint32_t seconds(uint32_t now) const {
    const uint32_t elapsed = now - started;
    return elapsed >= duration ? 0 : (duration - elapsed + 999) / 1000;
  }
  bool canExtend(uint32_t now) const {
    const auto left = seconds(now);
    return state == Step::Serve && left > 0 && left < kManualExtensionThresholdSeconds;
  }
  bool extend(uint32_t now) {
    if (!canExtend(now)) return false;
    // Rebase on every extension: even a session explicitly renewed for days
    // remains safe across millis() wrap and the expiry/grace arithmetic.
    duration = duration - (now - started) + kTimeoutMs;
    started = now;
    extensionUsed = true;
    return true;
  }
  // Preserve the original single automatic extension (and its consumption
  // by any manual extension). Polls and repeated progress never extend again.
  bool noteMediaProgress(uint32_t now){return !extensionUsed&&seconds(now)<=60&&extend(now);}
  bool finishingMedia(uint32_t now, bool media) const {
    return state == Step::Serve && !seconds(now) && (media||mediaGrace) &&
           now-started < duration+kMediaGraceMs && (!mediaDone||now-mediaDoneAt<20000);
  }
  Step next(uint32_t now, bool ready, bool alarm, bool cancel, bool media = false) {
    if (state == Step::Idle) return state;
    if(state==Step::Serve && !seconds(now)){
      if(media)mediaGrace=true;
      else if(mediaGrace&&!mediaDone){mediaDone=true;mediaDoneAt=now;}
    }
    if (alarm || cancel || (!seconds(now) && !finishingMedia(now, media))) state = Step::Close;
    else if (state == Step::Wait && ready) state = Step::Start;
    return state;
  }
  void finish() {
    started = 0;
    duration = kTimeoutMs;
    mediaGrace=mediaDone=extensionUsed=false;mediaDoneAt=0;
    state = Step::Idle;
  }
};

enum class Route { Reject, Status, Redirect, Close, Script, AudioCodec, Wifi, Edit, More, Settings, Configure, Media, Progress, Extend, Gallery, Thumb, DeletePhoto, SoundPreview, InboxMaintenance };
constexpr size_t kBodyLimit = 512;
constexpr size_t kSettingsLimit = 4096;
constexpr size_t kMediaLimit = 12U*1024U*1024U;

// Parse only a complete header. More preserves the buffer for fragmented POSTs.
inline Route route(char* request, const char* token = nullptr, size_t* mediaBytes = nullptr) {
  char* boundary = std::strstr(request, "\r\n\r\n");
  if (!boundary || boundary - request > 2044) return Route::Reject;
  const size_t received = std::strlen(boundary + 4);
  char* end = std::strstr(request, "\r\n");
  if (!end) return Route::Reject;
  *end = 0;
  const bool root = !std::strcmp(request, "GET / HTTP/1.1") ||
                    !std::strcmp(request, "GET / HTTP/1.0");
  const bool close = !std::strcmp(request, "POST /close HTTP/1.1");
  const bool script = !std::strcmp(request, "GET /app.js HTTP/1.1");
  const bool audioCodec = !std::strcmp(request, "GET /amr-codec.js HTTP/1.1");
  const bool wifi = !std::strcmp(request, "GET /wifi HTTP/1.1");
  const bool edit = !std::strcmp(request, "POST /wifi HTTP/1.1");
  const bool settings = !std::strcmp(request, "GET /settings HTTP/1.1");
  const bool configure = !std::strcmp(request, "POST /settings HTTP/1.1");
  const bool media = !std::strcmp(request, "POST /media HTTP/1.1");
  const bool gallery = !std::strcmp(request,"POST /gallery HTTP/1.1");
  const bool inboxMaintenance = !std::strcmp(request,"POST /inbox-maintenance HTTP/1.1");
  const bool soundPreview = !std::strcmp(request,"POST /sound-preview HTTP/1.1");
  const bool thumb = !std::strcmp(request,"POST /thumb HTTP/1.1");
  const bool deletePhoto = !std::strcmp(request,"POST /delete-photo HTTP/1.1");
  const bool progress = !std::strcmp(request, "GET /progress HTTP/1.1");
  const bool extend = !std::strcmp(request, "POST /extend HTTP/1.1");
  const bool probe = !std::strncmp(request, "GET /", 5);
  bool host = false, local = false, origin = false;
  bool length = false, form = false, authorized = false;
  size_t bytes = 0;
  *end = '\r';
  for (char* line = end + 2; *line; line = end + 2) {
    end = std::strstr(line, "\r\n");
    if (!end) return Route::Reject;
    if (end == line) break;
    *end = 0;
    char* value = std::strchr(line, ':');
    if (!value || value == line || std::strcspn(line, " \t") < size_t(value-line))
      return Route::Reject;
    char* colon = value;
    *value++ = 0;
    while (*value == ' ' || *value == '\t') ++value;
    if (!strcasecmp(line, "Host")) {
      if (host) return Route::Reject;
      host = true;
      local = !std::strcmp(value, "192.168.4.1") || !std::strcmp(value, "192.168.4.1:80");
    } else if (!strcasecmp(line, "Origin")) {
      if (origin || std::strcmp(value, "http://192.168.4.1")) return Route::Reject;
      origin = true;
    } else if (!strcasecmp(line, "X-Session")) {
      if (authorized || !token || std::strcmp(value, token)) return Route::Reject;
      authorized = true;
    } else if (!strcasecmp(line, "Content-Type") && (edit || configure || media || gallery || thumb || deletePhoto || soundPreview || inboxMaintenance)) {
      if (form || strcasecmp(value, media ? "application/octet-stream" : "application/x-www-form-urlencoded")) return Route::Reject;
      form = true;
    } else if (!strcasecmp(line, "Content-Length")) {
      if (length || !*value) return Route::Reject;
      length = true;
      for (; *value; ++value) {
        if (*value < '0' || *value > '9') return Route::Reject;
        bytes = bytes * 10 + (*value - '0');
        if (bytes > (media ? kMediaLimit : configure ? kSettingsLimit : kBodyLimit)) return Route::Reject;
      }
    } else if (!strcasecmp(line, "Transfer-Encoding")) {
      return Route::Reject;
    }
    *colon = ':';
    *end = '\r';
  }
  if (media) {
    if (!mediaBytes || !local || !origin || !authorized || !form || !length || !bytes) return Route::Reject;
    *mediaBytes=bytes; return Route::Media;
  }
  if (received > bytes || (!edit && !configure && !gallery && !thumb && !deletePhoto && !soundPreview && !inboxMaintenance && bytes)) return Route::Reject;
  if ((edit || configure || gallery || thumb || deletePhoto || soundPreview || inboxMaintenance) && local && origin && authorized && bytes && form)
    return received < bytes ? Route::More : inboxMaintenance ? Route::InboxMaintenance : deletePhoto ? Route::DeletePhoto : gallery ? Route::Gallery : thumb ? Route::Thumb : soundPreview ? Route::SoundPreview : configure ? Route::Configure : Route::Edit;
  if (settings && local) return Route::Settings;
  if (progress && local) return Route::Progress;
  if (extend && local && origin && authorized) return Route::Extend;
  if (wifi && local) return Route::Wifi;
  if (script && local) return Route::Script;
  if (audioCodec && local) return Route::AudioCodec;
  if (root && local) return Route::Status;
  if (close && local && origin) return Route::Close;
  return probe && host && !local ? Route::Redirect : Route::Reject;
}
}  // namespace setupportal
