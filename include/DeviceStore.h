#pragma once
#include "AlarmLogic.h"
#include "AnniversaryLogic.h"
#include "StorageRecord.h"
#include "WifiConfig.h"

namespace storage {
void begin();
bool healthy();
bool loadAlarm(bool mounted, alarmclock::AlarmConfig&, int64_t&);
bool saveAlarm(const alarmclock::AlarmConfig&, int64_t);
uint8_t brightness();
bool saveBrightness(uint8_t value);
bool autoOtaEnabled();
bool setAutoOtaEnabled(bool enabled);
bool reserveAutoOtaCheck(uint32_t now);
bool reserveAutoOtaVersion(uint64_t version);
bool relationship(anniversary::RelationshipDate& date);
bool saveRelationship(const anniversary::RelationshipDate& date);
void migrateServices(bool mounted);
bool loadWifi(wificonfig::Profiles&);
bool saveWifi(const wificonfig::Profiles&);
size_t service(Group group, char* out, size_t capacity);
bool servicePath(const char* path);
bool validRepository(const char* data, size_t length);
bool upload(const char* path, const char* data, size_t length);
void backupTick();
bool restore();
bool factoryReset();
#ifdef MATEJA_GRACE_DIAGNOSTIC
bool skipMount();
bool diagnostic(const char* action);
#endif
}  // namespace storage
