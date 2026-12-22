#include "HomeLogic.h"

#include <cstdio>
#include <cstring>

namespace home {
namespace {

constexpr const char* kWeekdays[] = {
    "nedelja", "ponedeljek", "torek", "sreda",
    "četrtek", "petek",      "sobota",
};

constexpr const char* kMonths[] = {
    "januar",    "februar", "marec",   "april",
    "maj",       "junij",   "julij",   "avgust",
    "september", "oktober", "november", "december",
};

void clearOutput(char* output, std::size_t outputSize) {
  if (output != nullptr && outputSize > 0) {
    output[0] = '\0';
  }
}

bool isDigit(char value) { return value >= '0' && value <= '9'; }

}  // namespace

const char* slovenianWeekday(int tmWday) {
  if (tmWday < 0 || tmWday >= 7) {
    return nullptr;
  }
  return kWeekdays[tmWday];
}

const char* slovenianMonth(int tmMon) {
  if (tmMon < 0 || tmMon >= 12) {
    return nullptr;
  }
  return kMonths[tmMon];
}

bool formatTime24(int hour, int minute, char* output, std::size_t outputSize) {
  clearOutput(output, outputSize);
  if (output == nullptr || outputSize < 6 || hour < 0 || hour > 23 ||
      minute < 0 || minute > 59) {
    return false;
  }

  output[0] = static_cast<char>('0' + hour / 10);
  output[1] = static_cast<char>('0' + hour % 10);
  output[2] = ':';
  output[3] = static_cast<char>('0' + minute / 10);
  output[4] = static_cast<char>('0' + minute % 10);
  output[5] = '\0';
  return true;
}

bool formatRingingTime(bool valid, int hour, int minute, char* output,
                       std::size_t outputSize) {
  clearOutput(output, outputSize);
  if (output == nullptr || outputSize < 6) {
    return false;
  }
  if (!valid) {
    std::strcpy(output, "--:--");
    return true;
  }
  return formatTime24(hour, minute, output, outputSize);
}

bool formatSlovenianDate(int tmWday, int day, int tmMon, char* output,
                         std::size_t outputSize) {
  clearOutput(output, outputSize);
  const char* weekday = slovenianWeekday(tmWday);
  const char* month = slovenianMonth(tmMon);
  if (output == nullptr || outputSize == 0 || weekday == nullptr ||
      month == nullptr || day < 1 || day > 31) {
    return false;
  }

  const int written =
      std::snprintf(output, outputSize, "%s, %d. %s", weekday, day, month);
  if (written < 0 || static_cast<std::size_t>(written) >= outputSize) {
    output[0] = '\0';
    return false;
  }
  return true;
}

bool formatUnreadBadge(std::uint32_t unreadCount, char* output,
                       std::size_t outputSize) {
  clearOutput(output, outputSize);
  if (output == nullptr || outputSize == 0) {
    return false;
  }
  if (unreadCount == 0) {
    return true;
  }
  if (unreadCount <= 9) {
    if (outputSize < 2) {
      return false;
    }
    output[0] = static_cast<char>('0' + unreadCount);
    output[1] = '\0';
    return true;
  }
  if (outputSize < 3) {
    return false;
  }
  output[0] = '9';
  output[1] = '+';
  output[2] = '\0';
  return true;
}

bool snoozeIndicatorVisible(bool snoozed) { return snoozed; }

bool isSnoozeIndicatorTouch(std::uint16_t x, std::uint16_t y, bool snoozed) {
  return snoozed && x >= 258 && x <= 311 && y >= 104 && y <= 135;
}

bool isHomeHeartTouch(std::uint16_t x, std::uint16_t y) {
  return x <= 38 && y <= 38;
}

int batteryPercentFromMv(std::uint16_t mv) {
  if (mv < 2500 || mv > 4300) return -1;
  struct Point { std::uint16_t mv; int percent; };
  // Approximate open-circuit curve; state of charge varies with load and temperature.
  constexpr Point points[] = {{3300,0},{3500,10},{3600,20},{3700,40},
    {3800,60},{3900,75},{4000,85},{4100,95},{4200,100}};
  if (mv <= points[0].mv) return 0;
  for (std::size_t i=1;i<sizeof(points)/sizeof(points[0]);++i) {
    if (mv <= points[i].mv) {
      const auto a=points[i-1], b=points[i];
      return a.percent + ((mv-a.mv)*(b.percent-a.percent)+(b.mv-a.mv)/2)/(b.mv-a.mv);
    }
  }
  return 100;
}

bool formatVolumePercent(std::uint8_t percent, char* output,
                         std::size_t outputSize) {
  clearOutput(output, outputSize);
  if (output == nullptr || outputSize < 5) {
    return false;
  }
  const int written = std::snprintf(output, outputSize, "%u%%",
                                    static_cast<unsigned>(percent));
  return written > 0 && static_cast<std::size_t>(written) < outputSize;
}

bool parseAlarmCommand(const char* command, AlarmStatus& status) {
  if (command == nullptr) {
    return false;
  }

  if (command[0] == 'a' && command[1] == ' ' && command[2] == 'o' &&
      command[3] == 'f' && command[4] == 'f' && command[5] == '\0') {
    status.softwareEnabled = false;
    return true;
  }

  if (command[0] != 'a' || command[1] != ' ' || command[2] != 'o' ||
      command[3] != 'n' || command[4] != ' ' || !isDigit(command[5]) ||
      !isDigit(command[6]) || command[7] != ' ' || !isDigit(command[8]) ||
      !isDigit(command[9]) || command[10] != '\0') {
    return false;
  }

  const int hour = (command[5] - '0') * 10 + command[6] - '0';
  const int minute = (command[8] - '0') * 10 + command[9] - '0';
  if (hour > 23 || minute > 59) {
    return false;
  }

  AlarmStatus parsed = status;
  parsed.softwareEnabled = true;
  parsed.hour = static_cast<std::uint8_t>(hour);
  parsed.minute = static_cast<std::uint8_t>(minute);
  status = parsed;
  return true;
}

std::size_t chooseRandomIndex(std::size_t count, std::size_t current,
                              std::uint32_t randomValue) {
  if (count <= 1) {
    return 0;
  }
  if (current >= count) {
    return static_cast<std::size_t>(randomValue) % count;
  }

  std::size_t chosen = static_cast<std::size_t>(randomValue) % (count - 1);
  if (chosen >= current) {
    ++chosen;
  }
  return chosen;
}

}  // namespace home
