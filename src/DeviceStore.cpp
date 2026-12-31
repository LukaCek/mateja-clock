#include "DeviceStore.h"
#include "AutoOtaPolicy.h"

#include <Arduino.h>
#include <SD.h>
#include <nvs.h>

#include <memory>

#include "ImmichConfig.h"
#include "NtfyConfig.h"
#include "SdArbiter.h"
#include "WifiConfig.h"
#ifdef MATEJA_GRACE_DIAGNOSTIC
#include "StorageStats.h"
#endif

namespace storage {
namespace {
#if defined(MATEJA_GRACE_DIAGNOSTIC)
constexpr char space[] = "mc2trial";
#define CONFIG_DIR "/clock/alarm-grace-fixture"
#elif defined(MATEJA_WORKER_DIAGNOSTIC_MODE) || \
    defined(MATEJA_SD_DIAGNOSTIC_FREQUENCY)
constexpr char space[] = "mc2dev";
#define CONFIG_DIR "/clock/dev-v2"
#else
constexpr char space[] = "mateja2";
#define CONFIG_DIR "/clock/config"
#endif
constexpr char legacy[] = CONFIG_DIR "/settings.json";
constexpr char stage[] = CONFIG_DIR "/v2.tmp";
constexpr const char* copies[] = {CONFIG_DIR "/v2.a", CONFIG_DIR "/v2.b"};
constexpr const char* paths[] = {nullptr,
                                 nullptr,
                                 nullptr,
                                 nullptr,
                                 wificonfig::kConfigPath,
                                 ntfyconfig::kConfigPath,
                                 immichconfig::kConfigPath,
                                 "/clock/config/ota.json"};
constexpr size_t limits[] = {0, 14, 1, 4, sizeof(wificonfig::Profiles), 4096, 1024, 255};
nvs_handle_t handle;
bool opened, reliable, dirty;
uint32_t due;
uint8_t phase;
uint8_t light = 230;
// The fence is advanced before modifying a critical slot. A torn transaction
// or loss of the newest blob must never authorize the previous schedule.
uint32_t fence;
bool resetBlocked;
bool resetting;
bool disaster;
bool readNumber(const char* key, uint32_t& value) {
  value = 0;
  auto result = nvs_get_u32(handle, key, &value);
  return result == ESP_OK || result == ESP_ERR_NVS_NOT_FOUND;
}
bool number(const char* key, uint32_t value) {
  uint32_t check;
  return nvs_set_u32(handle, key, value) == ESP_OK &&
         nvs_commit(handle) == ESP_OK &&
         nvs_get_u32(handle, key, &check) == ESP_OK && check == value;
}
using Bytes = std::unique_ptr<uint8_t[]>;
struct Pair {
  Group group;
  char key[3];
  Bytes buffer;
  uint32_t revision = 0;
  int newest = -1;
  bool damaged = false;
  uint32_t published = 0;
  bool gated() const { return group == Date || group >= Ntfy; }
  bool publish(uint32_t value) {
    const char marker[] = {'p', char('0' + group), 0};
    return number(marker, value);
  }
  explicit Pair(Group g)
      : group(g),
        key{char('0' + g), 'a', 0},
        buffer(new (std::nothrow) uint8_t[sizeof(Header) + limits[g]]) {}
  Header& header() { return *reinterpret_cast<Header*>(buffer.get()); }
  uint8_t* payload() { return buffer.get() + sizeof(Header); }
  bool scan() {
    if (!opened || !buffer) return false;
    uint32_t accepted = 0;
    const char marker[] = {'p', char('0' + group), 0};
    if (gated() && !readNumber(marker, published)) return false;
    if (group == Wifi && !readNumber("wrev", accepted)) return false;
    uint32_t bestCrc = 0;
    for (int i = 0; i < 2; ++i) {
      key[1] = 'a' + i;
      size_t n = sizeof(Header) + limits[group];
      auto err = nvs_get_blob(handle, key, buffer.get(), &n);
      if (err == ESP_ERR_NVS_NOT_FOUND) continue;
      if (err != ESP_OK && err != ESP_ERR_NVS_INVALID_LENGTH) return false;
      if (err != ESP_OK || n < sizeof(Header) || !valid(header(), group, n) ||
          !header().length ||
          (header().revision == revision && header().crc != bestCrc)) {
        damaged = true;
        continue;
      }
      // Staged profile lists are invisible until verified and published.
      // Existing single-SSID JSON predates the Wi-Fi publication key.
      if (group == Wifi && *payload() == 'W' && header().revision > accepted)
        continue;
      // Absent marker: pre-portal records. Otherwise zero-based revision
      // plus one also represents a previously unconfigured service.
      if (gated() && published && header().revision >= published) continue;
      if (header().revision > revision) {
        newest = i;
        revision = header().revision;
        bestCrc = header().crc;
      }
    }
    if (newest < 0) return true;
    key[1] = 'a' + newest;
    size_t n = sizeof(Header) + limits[group];
    return nvs_get_blob(handle, key, buffer.get(), &n) == ESP_OK &&
           valid(header(), group, n) && header().revision == revision;
  }
  bool put(const void* data, size_t n, bool repair = false) {
    if (resetting || !n || n > limits[group] || !scan() ||
        (damaged && !repair && !(group == Wifi && newest >= 0) &&
         !(gated() && (newest >= 0 || published == 1))))
      return false;
    if (!repair && newest >= 0 && (group != Alarm || revision == fence) &&
        header().length == n && !memcmp(data, payload(), n))
      return true;
    // Keep a full GC page and room for alarm writes even at provisioning time.
    nvs_stats_t stats{};
    const size_t entries = 3 + (n + 43) / 32;
    if (nvs_get_stats(nullptr, &stats) != ESP_OK ||
        stats.free_entries <
            126 + entries * (newest < 0 ? 2 : 1) + (group == Alarm ? 2 : 24) +
            (group == Wifi || gated() ? 1 : 0))
      return false;
    const uint32_t started = micros();
    if (group == Alarm && fence > revision) revision = fence;
    if (revision == UINT32_MAX || (gated() && revision >= UINT32_MAX-1)) return false;
    if (gated() && published != revision + 1 && !publish(revision + 1)) return false;
    ++revision;
    if (group == Alarm && fence) {
      if (!number("fence", revision)) return false;
      fence = revision;
    }
    key[1] = newest == 0 ? 'b' : 'a';
    memcpy(payload(), data, n);
    seal(header(), group, revision, n);
    size_t bytes = n + sizeof(Header);
    // Seed both slots with one logical revision on first provision. All
    // later changes only replace the inactive (older) record.
    for (int copy = 0; copy < (newest < 0 ? 2 : 1); ++copy) {
      if (copy) key[1] = 'b';
      if (nvs_set_blob(handle, key, buffer.get(), bytes) != ESP_OK ||
          nvs_commit(handle) != ESP_OK)
        return false;
      memset(buffer.get(), 0, bytes);
      if (nvs_get_blob(handle, key, buffer.get(), &bytes) != ESP_OK ||
          !valid(header(), group, bytes) || header().revision != revision ||
          header().length != n || memcmp(payload(), data, n))
        return false;
    }
    if (gated() && !publish(revision + 1)) {
      publish(revision);
      return false;
    }
    Serial.printf("[STORE] group=%u revision=%u bytes=%u write_us=%u\n",
                  unsigned(group), revision, bytes,
                  unsigned(micros() - started));
    if (group == Alarm && !fence) {
      if (!number("fence", revision)) return false;
      fence = revision;
    }
    if (group <= Date) {
      dirty = true;
      phase = 0;
      due = millis() + 5000;
    }
    return true;
  }
};

struct __attribute__((packed)) Schedule {
  int64_t handled;
  uint8_t enabled, hour, minute, days, snooze, volume;
  bool decode(alarmclock::AlarmConfig& c, int64_t& key) const {
    alarmclock::AlarmConfig parsed(enabled, hour, minute, days, snooze, volume);
    if (enabled > 1 || !validKey(handled) ||
        !alarmclock::validateAlarmConfig(parsed))
      return false;
    c = parsed;
    key = handled;
    return true;
  }
};
static_assert(sizeof(Schedule) == 14, "schedule wire format");
bool current(Pair& p, alarmclock::AlarmConfig& c, int64_t& key) {
  return p.scan() && !p.damaged && p.newest >= 0 && p.revision == fence &&
         p.header().length == sizeof(Schedule) &&
         reinterpret_cast<Schedule*>(p.payload())->decode(c, key);
}
size_t fileRead(const char* path, void* out, size_t cap) {
  File f = SD.open(path, FILE_READ);
  if (!f || !f.size() || f.size() > cap) return 0;
  const size_t n = f.size();
  return f.read(static_cast<uint8_t*>(out), n) == n ? n : 0;
}
bool validService(Group g, const char* data, size_t n) {
  if (!n || n > limits[g] || memchr(data, 0, n)) return false;
  switch (g) {
    case Wifi:
      return n <= wificonfig::kMaxConfigBytes && wificonfig::Parse(data, n).valid;
    case Ntfy:
      return ntfyconfig::Parse(data, n).valid;
    case Immich:
      return immichconfig::Parse(data, n).valid;
    case Ota:
      return validRepository(data, n);
    default:
      return false;
  }
}
}  // namespace

void begin() {
  light = 230;
  reliable = dirty = disaster = false;
  phase = 0;
  uint32_t reset;
  opened = nvs_open(space, NVS_READWRITE, &handle) == ESP_OK &&
           readNumber("fence", fence) && readNumber("reset", reset);
  resetBlocked = !opened || reset != 0;
  resetting = opened && reset == 1;
  if (!opened || resetting) return;
  Pair d(Display);
  if (d.scan() && d.newest >= 0) light = *d.payload();
}
bool healthy() { return reliable; }
uint8_t brightness() { return light; }
bool autoOtaEnabled(){uint32_t flag=0;return opened&&reliable&&!resetBlocked&&!resetting&&readNumber("otaauto",flag)&&flag==1;}
bool setAutoOtaEnabled(bool enabled){return opened&&reliable&&!resetBlocked&&!resetting&&number("otaauto",enabled?1U:0U);}
bool reserveAutoOtaCheck(uint32_t now){uint32_t next=0;return autoOtaEnabled()&&readNumber("otanext",next)&&autoota::checkDue(now,next)&&number("otanext",now+autoota::kCheckInterval);}
bool reserveAutoOtaVersion(uint64_t version){
  if(!autoOtaEnabled())return false;
  struct Attempt {uint64_t version,inverse;};
  Attempt prior{0,~uint64_t(0)};size_t bytes=sizeof(prior);const auto result=nvs_get_blob(handle,"otaattempt",&prior,&bytes);
  if(result==ESP_ERR_NVS_NOT_FOUND)prior={0,~uint64_t(0)};
  else if(result!=ESP_OK||bytes!=sizeof(prior)||prior.inverse!=~prior.version)return false;
  if(!autoota::attemptAllowed(version,prior.version))return false;
  const Attempt next{version,~version};
  if(nvs_set_blob(handle,"otaattempt",&next,sizeof(next))!=ESP_OK||nvs_commit(handle)!=ESP_OK)return false;
  Attempt readback{};bytes=sizeof(readback);
  return nvs_get_blob(handle,"otaattempt",&readback,&bytes)==ESP_OK&&bytes==sizeof(readback)&&readback.version==version&&readback.inverse==~version;
}

bool saveBrightness(uint8_t value) {
  if (!Pair(Display).put(&value, 1)) return false;
  light = value;
  return true;
}
bool loadAlarm(bool mounted, alarmclock::AlarmConfig& c, int64_t& key) {
  Pair p(Alarm);
  uint32_t done;
  if (!opened || resetting || !readNumber("migration", done)) return false;
  // Only the very first write may be resumed without a fence. No edit
  // can have occurred before migration was marked complete.
  if (!fence && !done && !resetBlocked) {
    Pair pending(Alarm);
    if (!pending.scan() || pending.damaged) return false;
    if (pending.newest >= 0) {
      if (pending.revision != 1 || !number("fence", 1)) return false;
      fence = 1;
    }
  }
  if (current(p, c, key)) {
    reliable = true;
    dirty = true;
    due = millis() + 5000;
    if (!done && !number("migration", 2)) return reliable = false;
    return true;
  }
  if (!mounted || resetBlocked || done || fence || p.damaged || p.newest >= 0)
    return false;
  disaster = SD.exists(copies[0]) || SD.exists(copies[1]) || SD.exists(stage);
  if (disaster) return false;
  char json[384]{};
  const size_t n = fileRead(legacy, json, sizeof(json) - 1);
  alarmclock::AlarmConfig parsed;
  int64_t handled = 0;
  if (!n || memchr(json, 0, n) ||
      !alarmclock::parseSettingsJson(json, parsed, handled, true) ||
      !validKey(handled) || !saveAlarm(parsed, handled))
    return false;
  c = parsed;
  key = handled;
  return true;
}
bool saveAlarm(const alarmclock::AlarmConfig& c, int64_t key) {
  Schedule data{key,        uint8_t(c.softwareEnabled),
                c.hour,     c.minute,
                c.daysMask, c.snoozeMinutes,
                c.volume};
  if (!opened || !alarmclock::validateAlarmConfig(c) || !validKey(key))
    return false;
  Pair p(Alarm);
  const bool first = !fence;
  reliable = p.put(&data, sizeof(data)) && (!first || number("migration", 2));
  if (!reliable) Serial.println("[STORE] ALARM SAVE FAILED");
  return reliable;
}
bool saveRelationship(const anniversary::RelationshipDate& date) {
  if (!anniversary::validRelationshipDate(date)) return false;
  uint32_t packed = date.year*10000 + date.month*100 + date.day;
  return Pair(Date).put(&packed, sizeof(packed));
}
bool relationship(anniversary::RelationshipDate& date) {
  Pair p(Date);
  if (!p.scan() || p.damaged) return false;
  if (p.newest < 0) {
    if (resetBlocked || disaster) date = anniversary::RelationshipDate{};
    if (!validDate(date.year, date.month, date.day)) return false;
    uint32_t packed = date.year * 10000 + date.month * 100 + date.day;
    return Pair(Date).put(&packed, sizeof(packed));
  }
  uint32_t packed;
  if (p.header().length != sizeof(packed)) return false;
  memcpy(&packed, p.payload(), 4);
  date = {int(packed / 10000), int(packed / 100 % 100), int(packed % 100)};
  return validDate(date.year, date.month, date.day);
}
bool servicePath(const char* path) {
  for (int g = Wifi; g <= Ota; ++g)
    if (!strcmp(path, paths[g])) return true;
  return false;
}
bool saveWifi(const wificonfig::Profiles& list) {
  if (!opened || resetting || !list.valid()) return false;
  uint32_t prior;
  Pair pair(Wifi);
  if (!readNumber("wrev", prior) || !pair.put(&list, list.bytes())) return false;
  if (pair.revision == prior) return true;
  // nvs_set_blob may already be visible when commit/readback fails.
  // Publish only after Pair::put has verified the complete record.
  if (number("wrev", pair.revision)) return true;
  number("wrev", prior);
  return false;
}

bool loadWifi(wificonfig::Profiles& list) {
  list = {};
  Pair pair(Wifi);
  if (resetting || !pair.scan()) return false;
  if (pair.newest < 0) return !pair.damaged;
  if (!list.decode(pair.payload(), pair.header().length)) return false;
  if (*pair.payload() != 'W') {
    // Keep using the validated legacy profile if migration cannot commit.
    Serial.println(saveWifi(list) ? "[WIFI] migrated" : "[WIFI] migration deferred");
  }
  return true;
}

bool upload(const char* path, const char* data, size_t n) {
  if (!strcmp(path, paths[Wifi])) {
    // Existing local USB recovery remains single-profile input, never a
    // replacement for the entire list.
    wificonfig::Profiles incoming, saved;
    if (!validService(Wifi, data, n) || !incoming.decode(data, n) ||
        !loadWifi(saved)) return false;
    const auto& item = incoming.items[0];
    return saved.put(item, saved.find(item.ssid) >= 0) && saveWifi(saved);
  }
  for (int g = Wifi; g <= Ota; ++g)
    if (!strcmp(path, paths[g]))
      return validService(Group(g), data, n) && Pair(Group(g)).put(data, n);
  return false;
}
void migrateServices(bool mounted) {
  if (!mounted || resetBlocked || disaster) return;
  for (int i = Wifi; i <= Ota; ++i) {
    Group g = Group(i);
    Pair p(g);
    char marker[] = {'m', char('0' + i), 0};
    uint32_t done;
    if (!readNumber(marker, done) || done || !p.scan() || p.damaged) continue;
    if (p.newest < 0) {
      if (!SD.exists(paths[i])) continue;
      Bytes buf(new (std::nothrow) uint8_t[limits[i]]);
      if (!buf) continue;
      size_t n = fileRead(paths[i], buf.get(), limits[i]);
      if (!upload(paths[i], reinterpret_cast<char*>(buf.get()), n)) {
        Serial.printf("[STORE] migration failed group=%d\n", i);
        continue;
      }
    }
    number(marker, 2);
  }
}
size_t service(Group g, char* out, size_t cap) {
  if (resetting) return 0;
  Pair p(g);
  if (!p.scan() || p.newest < 0 || p.header().length > cap) return 0;
  memcpy(out, p.payload(), p.header().length);
  return p.header().length;
}

namespace {
// Allow-list, never a dump of NVS, SD JSON or service fields.
struct Snapshot {
  Header header;
  uint32_t alarmRevision, displayRevision, dateRevision, date;
  Schedule schedule;
  uint8_t brightness, reserved;
};
static_assert(sizeof(Snapshot) == 44, "backup wire format");
constexpr uint8_t backupGroup = 0x81;
bool readCopy(const char* path, Snapshot& s) {
  alarmclock::AlarmConfig config;
  int64_t key;
  return fileRead(path, &s, sizeof(s)) == sizeof(s) &&
         valid(s.header, backupGroup, sizeof(s)) && s.alarmRevision &&
         s.schedule.decode(config, key) &&
         (!s.date ||
          validDate(s.date / 10000, s.date / 100 % 100, s.date % 100));
}
int latest(Snapshot (&s)[2]) {
  bool a = readCopy(copies[0], s[0]), b = readCopy(copies[1], s[1]);
  if (a && b) return s[1].header.revision > s[0].header.revision;
  return a ? 0 : b ? 1 : -1;
}
bool prepare(Snapshot& s) {
  Pair a(Alarm), d(Display), r(Date);
  s = {};
  alarmclock::AlarmConfig config;
  int64_t key;
  if (!current(a, config, key) || !d.scan() || !r.scan()) return false;
  s.alarmRevision = a.revision;
  s.displayRevision = d.revision;
  s.dateRevision = r.revision;
  memcpy(&s.schedule, a.payload(), sizeof(Schedule));
  s.brightness = light;
  if (r.newest >= 0 && r.header().length == 4) memcpy(&s.date, r.payload(), 4);
  return true;
}
bool writeStage(const Snapshot& s) {
  File f = SD.open(stage, FILE_WRITE);
  if (!f) return false;
  size_t written = f.write(reinterpret_cast<const uint8_t*>(&s), sizeof(s));
  f.flush();
  f.close();
  return written == sizeof(s);
}
// One bounded filesystem operation per idle pass. Do not retain open files
// or the SD lease across passes. A new NVS change cancels the entire job.
bool step() {
  static Snapshot s, previous;
  static const char* target;
  static bool found;
  Snapshot check{};
  switch (phase++) {
    case 0:
      found = false;
      target = copies[0];
      return prepare(s);
    case 1:
      return SD.exists(CONFIG_DIR) || SD.mkdir(CONFIG_DIR);
    case 2:
      found = readCopy(copies[0], previous);
      if (found) target = copies[1];
      return true;
    case 3:
      if (readCopy(copies[1], check) &&
          (!found || check.header.revision > previous.header.revision)) {
        found = true;
        previous = check;
        target = copies[0];
      }
      if (found) {
        s.header = previous.header;
        if (!memcmp(&s, &previous, sizeof(s))) {
          dirty = false;
          return true;
        }
      }
      if (s.header.revision == UINT32_MAX) return false;
      seal(s.header, backupGroup, s.header.revision + 1,
           sizeof(s) - sizeof(Header));
      return true;
    case 4:
      return writeStage(s);
    case 5:
      return readCopy(stage, check) && !memcmp(&s, &check, sizeof(s));
    case 6:
      return !SD.exists(target) || (found && SD.remove(target));
    case 7:
      return SD.rename(stage, target);
    case 8:
      dirty = false;
      return readCopy(target, check) && !memcmp(&s, &check, sizeof(s));
    default:
      return false;
  }
}
}  // namespace
void backupTick() {
  if (!dirty || !reliable || int32_t(millis() - due) < 0) return;
  SdArbiter::Guard sd(0);
  if (!sd) return;
  static uint32_t peak;
  if (!phase) peak = 0;
  const uint32_t start = micros();
  const bool ok = step();
  const uint32_t elapsed = micros() - start;
  if (elapsed > peak) peak = elapsed;
  if (ok && dirty) return;
  dirty = !ok;
  phase = 0;
  due = millis() + 300000;
  Serial.printf("[STORE] backup=%s peak_us=%u\n", dirty ? "failed" : "verified",
                peak);
}
bool restore() {
  if (!opened || resetting || reliable) return false;
  SdArbiter::Guard sd(0);
  Snapshot s[2]{};
  if (!sd) return false;
  int last = latest(s);
  if (last < 0) return false;
  Snapshot& chosen = s[last];
  chosen.schedule.enabled = 0;
  // A stale dismissal cannot authorize a ring: restore disabled, require
  // explicit review/re-arm. Preserve any newer recoverable high-water mark.
  Pair old(Alarm);
  alarmclock::AlarmConfig c;
  int64_t key;
  Pair existing(Alarm);
  if (current(existing, c, key) || !old.scan()) return false;
  if (old.newest >= 0 && old.header().length == sizeof(Schedule) &&
      reinterpret_cast<Schedule*>(old.payload())->decode(c, key) &&
      key > chosen.schedule.handled)
    chosen.schedule.handled = key;
  if (!number("reset", 2) ||
      !Pair(Alarm).put(&chosen.schedule, sizeof(Schedule), true) ||
      !number("migration", 2) || !saveBrightness(chosen.brightness))
    return false;
  return !chosen.date || Pair(Date).put(&chosen.date, 4);
}
bool factoryReset() {
  if (!opened || !number("reset", 1)) return false;
  reliable = false;
  resetting = true;
  // Never erase a namespace: the reset tombstone must survive a power cut.
  for (int g = Alarm; g <= Ota; ++g) {
    if (g == Date || g >= Ntfy) {
      char marker[] = {'p', char('0' + g), 0};
      auto err = nvs_erase_key(handle, marker);
      if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) return false;
    }
    for (char slot : {'a', 'b'}) {
      char key[] = {char('0' + g), slot, 0};
      auto err = nvs_erase_key(handle, key);
      if (err != ESP_OK && err != ESP_ERR_NVS_NOT_FOUND) return false;
    }
  }
  return nvs_commit(handle) == ESP_OK && number("otaauto",0) && number("otanext",0) && number("wrev", 0) && number("migration", 2) &&
         number("reset", 2);
}

#ifdef MATEJA_GRACE_DIAGNOSTIC
bool skipMount() {
  uint32_t skip;
  return opened && readNumber("skip", skip) && skip;
}
bool diagnostic(const char* action) {
  bool ok = false;
  if (!strcmp(action, "stats")) {
    storageStats();
    return true;
  }
  if (!strcmp(action, "absent"))
    ok = number("skip", 1);
  else if (!strcmp(action, "present"))
    ok = number("skip", 0);
  else if (!strcmp(action, "interrupt"))
    ok = number("fence", fence + 1);
  else if (!strcmp(action, "date")) {
    anniversary::RelationshipDate fixture(2024, 2, 29);
    ok = relationship(fixture);
  } else if (!strcmp(action, "cleanup")) {
    ok = nvs_erase_all(handle) == ESP_OK && nvs_commit(handle) == ESP_OK;
    for (auto path : {legacy, stage, copies[0], copies[1]})
      if (SD.exists(path) && !SD.remove(path)) ok = false;
    if (SD.exists(CONFIG_DIR) && !SD.rmdir(CONFIG_DIR)) ok = false;
    dirty = false;
  } else
    return false;
  Serial.printf("[GRACE_DIAG] %s=%s\n", action, ok ? "ok" : "failed");
  return true;
}
#endif
}  // namespace storage
