#include <unity.h>

#include "AnniversaryLogic.h"

using anniversary::Date;
using anniversary::RelationshipDate;

void setUp() {}
void tearDown() {}

static Date date(int year, int month, int day) {
  Date value;
  value.valid = true; value.year = year; value.month = month; value.day = day;
  return value;
}
static void validCalendarStart() {
  TEST_ASSERT_FALSE(anniversary::validRelationshipDate({2025,2,29}));
  TEST_ASSERT_FALSE(anniversary::validRelationshipDate({2100,2,29}));
  TEST_ASSERT_TRUE(anniversary::validRelationshipDate({2024,2,29}));
  TEST_ASSERT_FALSE(anniversary::anniversaryDue({2024,2,29},date(2026,1,10),0));
  TEST_ASSERT_TRUE(anniversary::anniversaryDue({2024,2,29},date(2026,1,11),0));
}

void testCompletedMonthsUsesCalendarBoundaries() {
  RelationshipDate start{2026, 4, 11};
  TEST_ASSERT_EQUAL(2026, start.year);
  TEST_ASSERT_EQUAL(4, start.month);
  TEST_ASSERT_EQUAL(11, start.day);
  TEST_ASSERT_EQUAL(5, anniversary::completedCalendarMonths(start, date(2026, 10, 10)));
  TEST_ASSERT_EQUAL(6, anniversary::completedCalendarMonths(start, date(2026, 10, 11)));
  TEST_ASSERT_EQUAL(7, anniversary::completedCalendarMonths(start, date(2026, 11, 11)));
}

void testSnapshotConversionChangesZeroBasedNovemberToEleven() {
  const Date converted = anniversary::fromLocalSnapshot(
      true, 2026, 10, 11, 0, 0);
  TEST_ASSERT_TRUE(converted.valid);
  TEST_ASSERT_EQUAL(11, converted.month);
  TEST_ASSERT_EQUAL(202611, anniversary::monthKey(converted));
  TEST_ASSERT_EQUAL(7, anniversary::completedCalendarMonths(
                           RelationshipDate(2026, 4, 11), converted));
}

void testCompletedMonthsHandlesYearRollover() {
  RelationshipDate start{2026, 4, 11};
  TEST_ASSERT_EQUAL(8, anniversary::completedCalendarMonths(start, date(2026, 12, 11)));
  TEST_ASSERT_EQUAL(9, anniversary::completedCalendarMonths(start, date(2027, 1, 11)));
  TEST_ASSERT_EQUAL(20, anniversary::completedCalendarMonths(start, date(2027, 12, 11)));
}

void testInvalidTimeNeverSchedules() {
  RelationshipDate start{2026, 4, 11};
  Date invalid;
  TEST_ASSERT_EQUAL(-1, anniversary::completedCalendarMonths(start, invalid));
  TEST_ASSERT_FALSE(anniversary::anniversaryDue(start, invalid, 0));
}

void testEleventhAndCatchupScheduleExactlyOnce() {
  RelationshipDate start{2026, 4, 11};
  TEST_ASSERT_FALSE(anniversary::anniversaryDue(start, date(2026, 11, 10), 0));
  TEST_ASSERT_FALSE(anniversary::anniversaryDue(start, date(2026, 11, 1), 0));
  TEST_ASSERT_TRUE(anniversary::anniversaryDue(start, date(2026, 11, 11), 0));
  TEST_ASSERT_TRUE(anniversary::anniversaryDue(start, date(2026, 11, 19), 0));
  TEST_ASSERT_FALSE(anniversary::anniversaryDue(start, date(2026, 11, 19), 202611));
  TEST_ASSERT_TRUE(anniversary::anniversaryDue(start, date(2026, 12, 11), 202611));
}

void testAnniversaryMonthHighWaterAndCalendarValidity() {
  RelationshipDate start{2024,2,11};
  TEST_ASSERT_FALSE(anniversary::anniversaryDue(start,date(2027,1,11),202702));
  TEST_ASSERT_FALSE(anniversary::anniversaryDue(start,date(2027,2,11),202702));
  TEST_ASSERT_TRUE(anniversary::anniversaryDue(start,date(2027,3,11),202702));
  TEST_ASSERT_EQUAL(0,anniversary::monthKey(date(2027,2,29)));
  TEST_ASSERT_EQUAL(-1,anniversary::completedCalendarMonths(start,date(2027,2,29)));
  TEST_ASSERT_EQUAL(202802,anniversary::monthKey(date(2028,2,29)));
}

void testInvitationPollingRequiresVisibleAwakeIncompleteIdle() {
  anniversary::PollConditions c;
  c.invitationVisible = true; c.screenAwake = true;
  TEST_ASSERT_TRUE(anniversary::shouldPollInvitation(c, 30000, 30000));
  c.screenAwake = false;
  TEST_ASSERT_FALSE(anniversary::shouldPollInvitation(c, 60000, 30000));
  c.screenAwake = true; c.galleryCompleted = true;
  TEST_ASSERT_FALSE(anniversary::shouldPollInvitation(c, 60000, 30000));
  c.galleryCompleted = false; c.syncActive = true;
  TEST_ASSERT_FALSE(anniversary::shouldPollInvitation(c, 60000, 30000));
  c.syncActive = false; c.invitationVisible = false;
  TEST_ASSERT_FALSE(anniversary::shouldPollInvitation(c, 60000, 30000));
}

void testGalleryPinsCommittedGeneration() {
  using anniversary::galleryWork;
  using anniversary::GalleryWork;
  TEST_ASSERT_EQUAL(GalleryWork::Hold, galleryWork(true, false, false));
  TEST_ASSERT_EQUAL(GalleryWork::Cancel, galleryWork(true, true, false));
  TEST_ASSERT_EQUAL(GalleryWork::Hold, galleryWork(true, true, true));
  TEST_ASSERT_EQUAL(GalleryWork::Proceed, galleryWork(false, true, true));
  TEST_ASSERT_EQUAL(GalleryWork::Proceed, galleryWork(false, false, false));
}

void testInvitationDeadlineAfterLongRefreshAndTimerWrap() {
  anniversary::PollConditions c;
  c.invitationVisible = c.screenAwake = true;
  const uint32_t finished = UINT32_MAX - 1000;
  const uint32_t due = finished + anniversary::kInvitationPollMs;
  TEST_ASSERT_FALSE(anniversary::shouldPollInvitation(c, finished, due));
  TEST_ASSERT_FALSE(anniversary::shouldPollInvitation(c, due - 1, due));
  TEST_ASSERT_TRUE(anniversary::shouldPollInvitation(c, due, due));
}

void testNewEditedUnchangedDeletedAreDistinct() {
  using anniversary::AssetChange;
  TEST_ASSERT_EQUAL(AssetChange::kNew, anniversary::classifyAsset(false, true, false));
  TEST_ASSERT_EQUAL(AssetChange::kEdited, anniversary::classifyAsset(true, true, false));
  TEST_ASSERT_EQUAL(AssetChange::kUnchanged, anniversary::classifyAsset(true, true, true));
  TEST_ASSERT_EQUAL(AssetChange::kDeleted, anniversary::classifyAsset(true, false, false));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(validCalendarStart);
  RUN_TEST(testCompletedMonthsUsesCalendarBoundaries);
  RUN_TEST(testSnapshotConversionChangesZeroBasedNovemberToEleven);
  RUN_TEST(testCompletedMonthsHandlesYearRollover);
  RUN_TEST(testInvalidTimeNeverSchedules);
  RUN_TEST(testEleventhAndCatchupScheduleExactlyOnce);
  RUN_TEST(testAnniversaryMonthHighWaterAndCalendarValidity);
  RUN_TEST(testInvitationPollingRequiresVisibleAwakeIncompleteIdle);
  RUN_TEST(testGalleryPinsCommittedGeneration);
  RUN_TEST(testInvitationDeadlineAfterLongRefreshAndTimerWrap);
  RUN_TEST(testNewEditedUnchangedDeletedAreDistinct);
  return UNITY_END();
}
