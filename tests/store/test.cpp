#include <Arduino.h>
#include <SD.h>
#include <nvs.h>

#include <cassert>
#include <ctime>
#include <fstream>

#include "DeviceStore.h"
using namespace storage;
using alarmclock::AlarmConfig;
bool storage::validRepository(const char*, size_t) { return false; }
constexpr auto legacyFile = "/clock/config/settings.json";
constexpr auto primary = "/clock/config/v2.a";
constexpr auto secondary = "/clock/config/v2.b";
constexpr int64_t yesterday = 202612110655LL, today = 202612120655LL;
AlarmConfig c;
int64_t key;
bool boot(bool sd) {
  begin();
  c = {};
  key = 0;
  return loadAlarm(false, c, key) || (sd && loadAlarm(true, c, key));
}
void backupNow() {
  nowMs += 6000;
  for (int i = 0; i < 10; ++i) backupTick();
}
int main() {
  char json[384];
  assert(alarmclock::serializeSettingsJson({true, 6, 55, 127, 1, 25}, yesterday,
                                           json, sizeof(json)));
  SD.files[legacyFile] = json;
  assert(!boot(false) && !healthy() && flash.data.empty());
  for (auto invalid :
       {"{}", "{\"version\":3}", "{\"alarm\":{\"enabled\":1}}"}) {
    SD.files[legacyFile] = invalid;
    assert(!boot(true) && flash.data.empty());
  }
  assert(!validKey(202602300655LL) && !validKey(202612112400LL));
  SD.files[legacyFile] = json;
  // Fail each set and commit, including migration completion. A failed
  // commit may already be visible after reboot, as with ESP-IDF NVS.
  for (int fail = 1; fail <= 8; ++fail) {
    flash = {};
    flash.failAt = fail;
    assert(!boot(true) && !healthy());
    flash.failAt = 0;
    assert(boot(true) && c.softwareEnabled && key == yesterday);
    int writes = flash.writes;
    assert(boot(false) && saveAlarm(c, key) && flash.writes == writes);
  }
  setenv("TZ", "UTC0", 1);
  tzset();
  std::tm time{};
  time.tm_year = 126;
  time.tm_mon = 11;
  time.tm_mday = 12;
  time.tm_hour = 6;
  time.tm_min = 55;
  const auto due = std::mktime(&time);
  const alarmclock::ClockSample boundary(true, due + 600, 2026, time.tm_yday, 6,
                                         12, 12, 7, 5);
  auto expired = boundary;
  ++expired.epochSeconds;
  alarmclock::AlarmEngine late(c);
  late.restoreLastHandledOccurrenceKey(key);
  assert(!late.update(expired));
  alarmclock::AlarmEngine engine(c);
  engine.restoreLastHandledOccurrenceKey(key);
  assert(engine.update(boundary) && engine.stop(boundary));
  assert(saveAlarm(c, engine.lastHandledOccurrenceKey()) && boot(false) &&
         key == today);
  alarmclock::AlarmEngine rebooted(c);
  rebooted.restoreLastHandledOccurrenceKey(key);
  assert(!rebooted.update(boundary));
  c.softwareEnabled = false;
  assert(saveAlarm(c, today) && boot(true) && !c.softwareEnabled &&
         key == today);
  assert(SD.files.at(legacyFile) == json);
  const Flash good = flash;
  for (int fail = 1; fail <= 4; ++fail) {
    flash = good;
    assert(boot(false));
    flash.failAt = flash.writes + fail;
    c.softwareEnabled = true;
    assert(!saveAlarm(c, today) && !healthy());
    assert(!boot(true) || key == today);
  }
  for (int index : {0, 10, 12}) {
    flash = good;
    flash.data.at("1a")[index] ^= 1;
    assert(!boot(true) && !healthy() && !c.softwareEnabled);
  }
  // Future schema with a correct CRC is not a supported record.
  flash = good;
  auto& future = flash.data.at("1a");
  future[10] = 3;
  const auto crc = checksum(future.data(), future.size());
  memcpy(&future[0], &crc, sizeof(crc));
  assert(!boot(true) && !healthy());
  flash = good;
  assert(boot(false));
  flash.corruptWrite = true;
  c.softwareEnabled = true;
  assert(!saveAlarm(c, today) && !healthy());
  assert(!boot(true));
  flash = good;
  flash.data.erase("1a");
  assert(!boot(true));
  flash = good;
  assert(boot(false));
  flash.free = 0;
  assert(!saveAlarm(c, 202612130655LL) && !healthy());
  flash = good;
  assert(boot(false));
  const std::string wifi = R"({"ssid":"demo","password":"fixture-secret"})";
  SD.files["/clock/config/wifi.json"] = R"({"ssid":"old"})";
  migrateServices(true);
  assert(upload("/clock/config/wifi.json", wifi.data(), wifi.size()));
  migrateServices(true);
  char data[512];
  assert(service(Wifi, data, sizeof(data)) == wifi.size());
  assert(!memcmp(data, wifi.data(), wifi.size()));
  assert(saveBrightness(170) && boot(false) && brightness() == 170);
  int count = flash.writes;
  assert(saveBrightness(170) && flash.writes == count);
  backupNow();
  const auto saved = SD.files.at(primary);
  assert(saved.size() == 44 &&
         saved.find("fixture-secret") == std::string::npos);
  c.softwareEnabled = true;
  assert(saveAlarm(c, today));
  SD.failRename = true;
  backupNow();
  assert(SD.files.at(primary) == saved && !SD.exists(secondary));
  SD.failRename = false;
  assert(boot(true) && c.softwareEnabled && !restore());
  backupNow();
  assert(SD.exists(secondary));
  std::ofstream("snapshot", std::ios::binary) << SD.files.at(secondary);
  flash = {};
  assert(!boot(true));
  migrateServices(true);
  assert(!service(Wifi, data, sizeof(data)));
  assert(restore() && boot(false) && !c.softwareEnabled && key == today);
  assert(brightness() == 170);
  assert(factoryReset() && !boot(true) && !healthy());
  migrateServices(true);
  assert(!service(Wifi, data, sizeof(data)));
  assert(restore() && boot(false) && !c.softwareEnabled);
  flash.failAt = flash.writes + 3;
  assert(!factoryReset() && !boot(true));
}
