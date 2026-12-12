#pragma once

#include <cstddef>
#include <cstdint>

namespace anniversary {

constexpr std::uint8_t kAnniversaryDay = 11;
constexpr std::uint32_t kInvitationPollMs = 30000;
constexpr std::uint32_t kInvitationRetryMs = 60000;

struct Date {
  int year = 0;
  int month = 0;  // 1..12 (TimeService::Snapshot is converted at the boundary)
  int day = 0;
  int hour = 0;
  int minute = 0;
  bool valid = false;
};

struct RelationshipDate {
  RelationshipDate() = default;
  RelationshipDate(int yearValue, int monthValue, int dayValue)
      : year(yearValue), month(monthValue), day(dayValue) {}
  int year = 2026;
  int month = 4;
  int day = 11;
};

bool validRelationshipDate(const RelationshipDate& value);
Date fromLocalSnapshot(bool valid, int year, int zeroBasedMonth, int day,
                       int hour = 0, int minute = 0);
int monthKey(const Date& date);
int completedCalendarMonths(const RelationshipDate& start, const Date& now);
bool anniversaryDue(const RelationshipDate& start, const Date& now,
                    int completedMonthKey);

struct PollConditions {
  bool invitationVisible = false;
  bool screenAwake = false;
  bool galleryCompleted = false;
  bool syncActive = false;
};

bool shouldPollInvitation(const PollConditions& conditions,
                          std::uint32_t nowMs,
                          std::uint32_t nextPollMs);

// Before journal preparation a refresh can be discarded. Afterwards the
// reader pins the committed generation until it leaves the gallery.
enum class GalleryWork : std::uint8_t { Proceed, Hold, Cancel };
GalleryWork galleryWork(bool browsing, bool syncActive, bool journalPrepared);

enum class AssetChange : std::uint8_t {
  kNew,
  kEdited,
  kUnchanged,
  kDeleted,
};

AssetChange classifyAsset(bool existsLocally, bool existsRemotely,
                          bool versionMatches);

}  // namespace anniversary
