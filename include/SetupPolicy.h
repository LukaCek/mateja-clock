#pragma once

#include <cstdint>
#include <cstring>
#include <strings.h>

namespace setupportal {
constexpr uint32_t kTimeoutMs = 600000;
enum class Step { Idle, Wait, Start, Serve, Close };

// Main-loop owned. Only local touch or USB can enter Wait. HTTP never resets time.
struct Session {
  uint32_t started = 0;
  Step state = Step::Idle;

  bool request(uint32_t now, bool ota, bool alarm) {
    if (state != Step::Idle || ota || alarm) return false;
    started = now;
    state = Step::Wait;
    return true;
  }
  uint32_t seconds(uint32_t now) const {
    const uint32_t elapsed = now - started;
    return elapsed >= kTimeoutMs ? 0 : (kTimeoutMs - elapsed + 999) / 1000;
  }
  Step next(uint32_t now, bool ready, bool alarm, bool cancel) {
    if (state == Step::Idle) return state;
    if (alarm || cancel || !seconds(now)) state = Step::Close;
    else if (state == Step::Wait && ready) state = Step::Start;
    return state;
  }
  void finish() {
    started = 0;
    state = Step::Idle;
  }
};

enum class Route { Reject, Status, Redirect, Close, Script, Wifi, Edit, More, Settings, Configure };
constexpr size_t kBodyLimit = 512;
constexpr size_t kSettingsLimit = 4096;

// Parse only a complete header. More preserves the buffer for fragmented POSTs.
inline Route route(char* request, const char* token = nullptr) {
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
  const bool wifi = !std::strcmp(request, "GET /wifi HTTP/1.1");
  const bool edit = !std::strcmp(request, "POST /wifi HTTP/1.1");
  const bool settings = !std::strcmp(request, "GET /settings HTTP/1.1");
  const bool configure = !std::strcmp(request, "POST /settings HTTP/1.1");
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
    } else if (!strcasecmp(line, "Content-Type") && (edit || configure)) {
      if (form || strcasecmp(value, "application/x-www-form-urlencoded")) return Route::Reject;
      form = true;
    } else if (!strcasecmp(line, "Content-Length")) {
      if (length || !*value) return Route::Reject;
      length = true;
      for (; *value; ++value) {
        if (*value < '0' || *value > '9') return Route::Reject;
        bytes = bytes * 10 + (*value - '0');
        if (bytes > (configure ? kSettingsLimit : kBodyLimit)) return Route::Reject;
      }
    } else if (!strcasecmp(line, "Transfer-Encoding")) {
      return Route::Reject;
    }
    *colon = ':';
    *end = '\r';
  }
  if (received > bytes || (!edit && !configure && bytes)) return Route::Reject;
  if ((edit || configure) && local && origin && authorized && bytes && form)
    return received < bytes ? Route::More : configure ? Route::Configure : Route::Edit;
  if (settings && local) return Route::Settings;
  if (wifi && local) return Route::Wifi;
  if (script && local) return Route::Script;
  if (root && local) return Route::Status;
  if (close && local && origin) return Route::Close;
  return probe && host && !local ? Route::Redirect : Route::Reject;
}
}  // namespace setupportal
