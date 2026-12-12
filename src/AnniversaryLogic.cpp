#include "AnniversaryLogic.h"

namespace anniversary {

bool validRelationshipDate(const RelationshipDate& value) {
  return value.year >= 2000 && value.year <= 2200 && value.month >= 1 &&
         value.month <= 12 && value.day >= 1 && value.day <= 31;
}

Date fromLocalSnapshot(bool valid, int year, int zeroBasedMonth, int day,
                       int hour, int minute) {
  Date result;
  result.valid = valid;
  result.year = year;
  result.month = zeroBasedMonth + 1;
  result.day = day;
  result.hour = hour;
  result.minute = minute;
  return result;
}

int monthKey(const Date& date) {
  return date.valid && date.month >= 1 && date.month <= 12
             ? date.year * 100 + date.month
             : 0;
}

int completedCalendarMonths(const RelationshipDate& start, const Date& now) {
  if (!validRelationshipDate(start) || !now.valid) return -1;
  int months = (now.year - start.year) * 12 + (now.month - start.month);
  if (now.day < start.day) --months;
  return months < 0 ? -1 : months;
}

bool anniversaryDue(const RelationshipDate& start, const Date& now,
                    int completedMonthKey) {
  if (completedCalendarMonths(start, now) < 0 || now.day < kAnniversaryDay) {
    return false;
  }
  const int key = monthKey(now);
  return key != 0 && key != completedMonthKey;
}

bool shouldPollInvitation(const PollConditions& conditions,
                          std::uint32_t nowMs,
                          std::uint32_t nextPollMs) {
  return conditions.invitationVisible && conditions.screenAwake &&
         !conditions.galleryCompleted && !conditions.syncActive &&
         static_cast<std::int32_t>(nowMs - nextPollMs) >= 0;
}

GalleryWork galleryWork(bool browsing, bool syncActive, bool journalPrepared) {
  if (!browsing) return GalleryWork::Proceed;
  return !syncActive || journalPrepared ? GalleryWork::Hold : GalleryWork::Cancel;
}

AssetChange classifyAsset(bool existsLocally, bool existsRemotely,
                          bool versionMatches) {
  if (!existsRemotely) return AssetChange::kDeleted;
  if (!existsLocally) return AssetChange::kNew;
  return versionMatches ? AssetChange::kUnchanged : AssetChange::kEdited;
}

}  // namespace anniversary
