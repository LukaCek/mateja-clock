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
  // Automatic permission is separate from brightness/alarm and defaults off.
  const Flash beforeAuto = flash;
  assert(!autoOtaEnabled()&&!reserveAutoOtaCheck(1800000000U)&&!reserveAutoOtaVersion(123));
  assert(setAutoOtaEnabled(true)&&autoOtaEnabled());
  assert(!reserveAutoOtaCheck(0)&&reserveAutoOtaCheck(1800000000U)&&!reserveAutoOtaCheck(1800000001U));
  assert(reserveAutoOtaVersion(123)&&!reserveAutoOtaVersion(123)&&!reserveAutoOtaVersion(122));
  assert(boot(false)&&autoOtaEnabled()&&!reserveAutoOtaVersion(123)&&!reserveAutoOtaCheck(1800001000U));
  assert(reserveAutoOtaCheck(1800043200U)&&reserveAutoOtaVersion(124));
  flash.corruptWrite=true;assert(!reserveAutoOtaVersion(125));flash.corruptWrite=false;assert(boot(false)&&!reserveAutoOtaVersion(126));
  assert(setAutoOtaEnabled(false)&&!autoOtaEnabled()&&!reserveAutoOtaVersion(126));
  flash=beforeAuto;assert(boot(false));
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
  char data[sizeof(wificonfig::Profiles)];
  wificonfig::Profiles profiles;
  assert(loadWifi(profiles) && profiles.count == 2);
  assert(profiles.find("old") == 0 && profiles.find("demo") == 1);
  assert(!strcmp(profiles.items[1].password,"fixture-secret"));
  const Flash migrated = flash;
  const char* photos = "/clock/config/immich.json";
  const char* oldAlbum = R"({"version":1,"base_url":"https://host","api_key":"fixture","album":"Mateja CLK"})";
  const char* newAlbum = R"({"version":1,"base_url":"https://host","api_key":"fixture","album":"Trip","album_id":"12345678-1234-1234-1234-123456789012"})";
  assert(upload(photos, oldAlbum, strlen(oldAlbum)));
  const Flash configured = flash;
  for (int fault=1; fault<=5; ++fault) {
    flash = configured;
    if (fault<=4) flash.failAt = flash.writes+fault;
    else flash.corruptWrite = true;
    assert(!upload(photos,newAlbum,strlen(newAlbum)));
    assert(boot(false));
    assert(service(Immich,data,sizeof(data))==strlen(oldAlbum));
    assert(!memcmp(data,oldAlbum,strlen(oldAlbum)));
  }
  flash = configured;
  assert(upload(photos,newAlbum,strlen(newAlbum)) && boot(false));
  assert(service(Immich,data,sizeof(data))==strlen(newAlbum));
  assert(!memcmp(data,newAlbum,strlen(newAlbum)));
  assert(!saveRelationship({2025,2,29}) && saveRelationship({2024,2,29}));
  anniversary::RelationshipDate leap;
  assert(boot(false) && relationship(leap) && leap.year==2024 && leap.day==29);
  flash = migrated;
  // Start with the exact deployed v2 envelope and legacy JSON payload.
  flash = good;
  std::string blob(sizeof(Header)+wifi.size(), '\0');
  memcpy(&blob[sizeof(Header)], wifi.data(), wifi.size());
  seal(*reinterpret_cast<Header*>(&blob[0]), Wifi, 1, wifi.size());
  flash.data["4a"] = flash.data["4b"] = blob;
  const Flash legacy = flash;
  for (int fault = 1; fault <= 4; ++fault) {
    flash = legacy;
    flash.failAt = flash.writes + fault;
    assert(loadWifi(profiles) && profiles.count == 1 && profiles.find("demo") == 0);
    assert(!strcmp(profiles.items[0].password,"fixture-secret"));
    assert(boot(false) && loadWifi(profiles) && profiles.count == 1);
  }
  const int afterMigration = flash.writes;
  assert(boot(false) && loadWifi(profiles) && flash.writes == afterMigration);
  for (int i=1; i<=9; ++i) {
    wificonfig::Profile item;
    snprintf(item.ssid,sizeof(item.ssid),"network-%d",i);
    assert(profiles.put(item,false) && saveWifi(profiles));
    assert(boot(false) && loadWifi(profiles) && profiles.count == i+1);
    assert(!strcmp(profiles.items[0].password,"fixture-secret"));
  }
  assert(flash.data.at("4a").size()==1007 || flash.data.at("4b").size()==1007);
  const Flash full = flash;
  auto updated = profiles;
  strcpy(updated.items[0].password,"updated-fixture");
  for (int fault=1; fault<=6; ++fault) {
    flash = full;
    if (fault<=4) flash.failAt=flash.writes+fault;
    if (fault==5) flash.corruptWrite=true;
    if (fault==6) flash.free=170;
    assert(!saveWifi(updated));
    assert(boot(false) && loadWifi(profiles) && profiles.count==10);
    assert(!strcmp(profiles.items[0].password,"fixture-secret"));
  }
  flash = full;
  assert(saveWifi(updated) && boot(false) && loadWifi(profiles));
  assert(!strcmp(profiles.items[0].password,"updated-fixture"));
  assert(profiles.remove("demo") && saveWifi(profiles) && boot(false));
  assert(loadWifi(profiles) && profiles.count==9 && profiles.find("demo")==-1);
  flash = migrated;
  assert(boot(false));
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
