#pragma once

#include <cstdint>
#include <cstring>
#include <strings.h>

namespace setupportal {
constexpr uint32_t kTimeoutMs = 600000;
enum class Step { Idle, Wait, Start, Serve, Close };

// Main-loop owned. Only a local tap can enter Wait. No HTTP path resets time.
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

enum class Route { Reject, Status, Redirect, Close };

// Exactly one request per socket; only the same-origin empty form may close.
inline Route route(char* request) {
  const char* boundary = std::strstr(request, "\r\n\r\n");
  if (!boundary || boundary[4]) return Route::Reject;
  char* end = std::strstr(request, "\r\n");
  if (!end) return Route::Reject;
  *end = 0;
  const bool root = !std::strcmp(request, "GET / HTTP/1.1") ||
                    !std::strcmp(request, "GET / HTTP/1.0");
  const bool close = !std::strcmp(request, "POST /close HTTP/1.1");
  const bool probe = !std::strncmp(request, "GET /", 5);
  bool host = false, local = false, origin = false;
  for (char* line = end + 2; *line; line = end + 2) {
    end = std::strstr(line, "\r\n");
    if (!end) return Route::Reject;
    if (end == line) break;
    *end = 0;
    char* value = std::strchr(line, ':');
    if (!value) return Route::Reject;
    *value++ = 0;
    while (*value == ' ' || *value == '\t') ++value;
    if (!strcasecmp(line, "Host")) {
      if (host) return Route::Reject;
      host = true;
      local = !std::strcmp(value, "192.168.4.1") || !std::strcmp(value, "192.168.4.1:80");
    } else if (!strcasecmp(line, "Origin")) {
      if (origin || std::strcmp(value, "http://192.168.4.1")) return Route::Reject;
      origin = true;
    } else if (!strcasecmp(line, "Transfer-Encoding") ||
               (!strcasecmp(line, "Content-Length") && std::strcmp(value, "0"))) {
      return Route::Reject;
    }
  }
  if (root && local) return Route::Status;
  if (close && local && origin) return Route::Close;
  return probe && host && !local ? Route::Redirect : Route::Reject;
}
}  // namespace setupportal
