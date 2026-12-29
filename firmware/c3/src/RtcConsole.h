#pragma once
#include <cstdint>
#include <cstring>
#include "RtcPolicy.h"

// A bounded, line-oriented USB console, independent of the binary UART link.
namespace rtcconsole {
enum class Action { None, Read, Set, Invalid, CydLogOn, CydLogOff, CydLogStatus };
struct Command { Action action; std::uint32_t epoch; };
class Parser {
 public:
  Command push(unsigned char c) {
    if (c == '\n' || c == '\r') {
      Command command = {Action::None, 0};
      if (discard_) command.action = Action::Invalid;
      else if (length_) {
        line_[length_] = 0;
        command = parse();
      }
      length_ = 0;
      discard_ = false;
      return command;
    }
    if (discard_) return {Action::None, 0};
    if (c < 32 || c > 126 || length_ >= sizeof(line_) - 1) discard_ = true;
    else line_[length_++] = static_cast<char>(c);
    return {Action::None, 0};
  }
 private:
  Command parse() const {
    if (std::strcmp(line_, "!rtc") == 0) return {Action::Read, 0};
    if (std::strcmp(line_, "!cydlog on") == 0) return {Action::CydLogOn,0};
    if (std::strcmp(line_, "!cydlog off") == 0) return {Action::CydLogOff,0};
    if (std::strcmp(line_, "!cydlog status") == 0) return {Action::CydLogStatus,0};
    constexpr char prefix[] = "!rtc set ";
    if (std::strncmp(line_, prefix, sizeof(prefix)-1) != 0)
      return {Action::Invalid, 0};
    const char* p = line_ + sizeof(prefix)-1;
    if (!*p) return {Action::Invalid, 0};
    std::uint32_t epoch = 0;
    for (; *p; ++p) {
      if (*p < '0' || *p > '9') return {Action::Invalid, 0};
      const auto digit = static_cast<std::uint32_t>(*p - '0');
      if (epoch > (UINT32_MAX - digit) / 10u) return {Action::Invalid, 0};
      epoch = epoch * 10u + digit;
    }
    return rtcpolicy::epochPlausible(epoch) ? Command{Action::Set, epoch}
                                          : Command{Action::Invalid, 0};
  }
  char line_[32] = {};
  unsigned length_ = 0;
  bool discard_ = false;
};
}  // namespace rtcconsole
