#pragma once

#include "SetupPolicy.h"
#include "WifiConfig.h"

namespace setupportal {
enum class Result { Idle, Invalid, Duplicate, Full, Testing, Failed, Storage, Saved, Removed };

// Decode in place. Reject repeated names, embedded NULs and extra fields.
struct Form {
  struct Field { char* name; char* value; };
  Field fields[10]{};
  size_t count = 0;
  const char* get(const char* name) const {
    for (size_t i = 0; i < count; ++i)
      if (!std::strcmp(fields[i].name, name)) return fields[i].value;
    return nullptr;
  }
  static int hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
  }
  static bool decode(char* s) {
    char* out = s;
    while (*s) {
      char c = *s++;
      if (c == '+') c = ' ';
      else if (c == '%') {
        if (hex(s[0]) < 0 || hex(s[1]) < 0) return false;
        c = char(hex(s[0]) * 16 + hex(s[1]));
        s += 2;
      }
      if (uint8_t(c) < 32 || c == 127) return false;
      *out++ = c;
    }
    *out = 0;
    return true;
  }
  bool parse(char* body, size_t limit = kBodyLimit) {
    if (!body || std::strlen(body) > limit) return false;
    while (body) {
      char* next = std::strchr(body, '&');
      if (next) *next++ = 0;
      char* value = std::strchr(body, '=');
      if (!value || value == body || count == 10) return false;
      *value++ = 0;
      if (get(body) || !decode(value)) return false;
      fields[count++] = {body, value};
      body = next;
    }
    return true;
  }
};

struct WifiEdit {
  wificonfig::Profile candidate;
  bool edit = false;
  uint32_t started = 0;
  Result result = Result::Idle;

  Result prepare(char* body, const wificonfig::Profiles& saved) {
    Form form;
    if (!form.parse(body)) return Result::Invalid;
    const char* op = form.get("op");
    const char* name = form.get("ssid");
    if (!op || !name || !*name || std::strlen(name) > 32) return Result::Invalid;
    const int i = saved.find(name);
    if (!std::strcmp(op, "delete")) {
      const auto confirm = form.get("confirm");
      if (i < 0 || form.count != 3 || !confirm || std::strcmp(confirm, "yes"))
        return Result::Invalid;
      std::strcpy(candidate.ssid, name);
      return Result::Removed;
    }
    edit = !std::strcmp(op, "edit");
    if (!edit && std::strcmp(op, "add")) return Result::Invalid;
    if (edit && i < 0) return Result::Invalid;
    if (!edit && i >= 0) return Result::Duplicate;
    if (!edit && saved.count == wificonfig::kCapacity) return Result::Full;
    const char* mode = form.get("mode");
    const char* password = form.get("password");
    const char* hidden = form.get("hidden");
    if (form.count != 5 || !mode || !password || !hidden ||
        (std::strcmp(hidden, "0") && std::strcmp(hidden, "1"))) return Result::Invalid;
    if (!std::strcmp(mode, "keep") && edit && !*password)
      password = saved.items[i].password;
    else if (!std::strcmp(mode, "replace")) {
      if (!*password || std::strlen(password) > 64) return Result::Invalid;
    } else if (std::strcmp(mode, "open") || *password) return Result::Invalid;
    std::strcpy(candidate.ssid, name);
    std::strcpy(candidate.password, password);
    candidate.hidden = *hidden == '1';
    return candidate.valid() ? Result::Testing : Result::Invalid;
  }
};
}  // namespace setupportal
