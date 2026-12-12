#include <unity.h>

#include <cstdio>
#include <cstring>

#include "ImmichSyncLogic.h"

namespace {

immichsync::RemoteAsset remoteAsset(std::size_t number,
                                    const char* updatedAt = "2026-01-01T00:00:00Z",
                                    const char* checksum = "checksum",
                                    bool isEdited = false,
                                    const char* fingerprint = "") {
  immichsync::RemoteAsset asset;
  std::snprintf(asset.id, sizeof(asset.id), "asset-%03lu",
                static_cast<unsigned long>(number));
  std::strcpy(asset.updatedAt, updatedAt);
  std::strcpy(asset.checksum, checksum);
  asset.isEdited = isEdited;
  std::strcpy(asset.editFingerprint, fingerprint);
  asset.complete = true;
  return asset;
}

immichsync::LocalAsset localAsset(const immichsync::RemoteAsset& remote) {
  immichsync::LocalAsset asset;
  std::strcpy(asset.id, remote.id);
  std::strcpy(asset.updatedAt, remote.updatedAt);
  std::strcpy(asset.checksum, remote.checksum);
  asset.isEdited = remote.isEdited;
  std::strcpy(asset.editFingerprint, remote.editFingerprint);
  asset.complete = true;
  return asset;
}

immichsync::RemoteSnapshot remoteSnapshot(std::size_t count) {
  immichsync::RemoteSnapshot snapshot;
  std::strcpy(snapshot.albumName, immichsync::kCanonicalAlbumName);
  snapshot.status = immichsync::FetchStatus::kComplete;
  snapshot.paginationComplete = true;
  snapshot.expectedAssetCount = count;
  snapshot.assetCount = count;
  for (std::size_t index = 0; index < count; ++index) {
    snapshot.assets[index] = remoteAsset(index);
  }
  return snapshot;
}

immichsync::LocalSnapshot matchingLocal(
    const immichsync::RemoteSnapshot& remote) {
  immichsync::LocalSnapshot local;
  local.assetCount = remote.assetCount;
  local.lastSuccessfulRemoteCount = remote.assetCount;
  for (std::size_t index = 0; index < remote.assetCount; ++index) {
    local.assets[index] = localAsset(remote.assets[index]);
  }
  return local;
}

void testCanonicalAlbumNameIsExact() {
  TEST_ASSERT_EQUAL_STRING("Mateja CLK", immichsync::kCanonicalAlbumName);
}

void testCanonicalEditInputUsesOrderAndCanonicalFieldsButNotIds() {
  immichsync::Edit edits[2];
  std::strcpy(edits[0].id, "generated-id-a");
  std::strcpy(edits[0].action, "crop");
  edits[0].parameterCount = 3;
  std::strcpy(edits[0].parameters[0].name, "width");
  std::strcpy(edits[0].parameters[0].value, "100");
  std::strcpy(edits[0].parameters[1].name, "id");
  std::strcpy(edits[0].parameters[1].value, "nested-id-a");
  std::strcpy(edits[0].parameters[2].name, "height");
  std::strcpy(edits[0].parameters[2].value, "80");
  std::strcpy(edits[1].action, "rotate");
  edits[1].parameterCount = 1;
  std::strcpy(edits[1].parameters[0].name, "degrees");
  std::strcpy(edits[1].parameters[0].value, "90");

  char first[immichsync::kMaxEditFingerprintBytes];
  char second[immichsync::kMaxEditFingerprintBytes];
  TEST_ASSERT_TRUE(immichsync::buildCanonicalEditFingerprintInput(
      edits, 2, first, sizeof(first)));

  std::strcpy(edits[0].id, "generated-id-b");
  std::strcpy(edits[0].parameters[1].value, "nested-id-b");
  immichsync::EditParameter swap = edits[0].parameters[0];
  edits[0].parameters[0] = edits[0].parameters[2];
  edits[0].parameters[2] = swap;
  TEST_ASSERT_TRUE(immichsync::buildCanonicalEditFingerprintInput(
      edits, 2, second, sizeof(second)));
  TEST_ASSERT_EQUAL_STRING(first, second);

  immichsync::Edit editSwap = edits[0];
  edits[0] = edits[1];
  edits[1] = editSwap;
  TEST_ASSERT_TRUE(immichsync::buildCanonicalEditFingerprintInput(
      edits, 2, second, sizeof(second)));
  TEST_ASSERT_NOT_EQUAL(0, std::strcmp(first, second));
}

void testInitial78ProducesOnlyAdds() {
  const immichsync::RemoteSnapshot remote = remoteSnapshot(78);
  const immichsync::LocalSnapshot local;
  const immichsync::DiffPlan plan =
      immichsync::buildDiffPlan(remote, local, true);
  TEST_ASSERT_EQUAL(immichsync::PlanError::kNone, plan.error);
  TEST_ASSERT_EQUAL_UINT32(78, plan.entryCount);
  TEST_ASSERT_EQUAL_UINT32(78, plan.addCount);
  TEST_ASSERT_EQUAL(immichsync::DiffAction::kAdd, plan.entries[0].action);
  TEST_ASSERT_EQUAL_STRING("asset-000", plan.entries[0].assetId);
  TEST_ASSERT_EQUAL_STRING("asset-077", plan.entries[77].assetId);
}

void testNoChangeProducesOnlyUnchanged() {
  const immichsync::RemoteSnapshot remote = remoteSnapshot(78);
  const immichsync::LocalSnapshot local = matchingLocal(remote);
  const immichsync::DiffPlan plan =
      immichsync::buildDiffPlan(remote, local, true);
  TEST_ASSERT_EQUAL(immichsync::PlanError::kNone, plan.error);
  TEST_ASSERT_EQUAL_UINT32(78, plan.unchangedCount);
  TEST_ASSERT_EQUAL_UINT32(0, plan.addCount + plan.updateCount + plan.removeCount);
}

void testAddEditAndRemoveProduceDeterministicFullPlan() {
  immichsync::RemoteSnapshot remote = remoteSnapshot(3);
  remote.assets[1] = remoteAsset(1, "2026-02-01T00:00:00Z", "new-checksum",
                                 true, "canonical-edits-v2");
  remote.assets[2] = remoteAsset(3);

  immichsync::LocalSnapshot local;
  local.assetCount = 3;
  local.lastSuccessfulRemoteCount = 3;
  local.assets[0] = localAsset(remoteAsset(0));
  local.assets[1] = localAsset(remoteAsset(1));
  local.assets[2] = localAsset(remoteAsset(2));

  const immichsync::DiffPlan plan =
      immichsync::buildDiffPlan(remote, local, true);
  TEST_ASSERT_EQUAL(immichsync::PlanError::kNone, plan.error);
  TEST_ASSERT_EQUAL_UINT32(4, plan.entryCount);
  TEST_ASSERT_EQUAL(immichsync::DiffAction::kUnchanged, plan.entries[0].action);
  TEST_ASSERT_EQUAL(immichsync::DiffAction::kUpdate, plan.entries[1].action);
  TEST_ASSERT_EQUAL(immichsync::DiffAction::kAdd, plan.entries[2].action);
  TEST_ASSERT_EQUAL(immichsync::DiffAction::kRemove, plan.entries[3].action);
  TEST_ASSERT_EQUAL_STRING("asset-002", plan.entries[3].assetId);
}

void testZeroAndOneRemoteAreRejectedWithoutRemovals() {
  const immichsync::RemoteSnapshot remote = remoteSnapshot(0);
  const immichsync::LocalSnapshot local = matchingLocal(remoteSnapshot(4));
  const immichsync::DiffPlan plan =
      immichsync::buildDiffPlan(remote, local, true);
  TEST_ASSERT_EQUAL(immichsync::PlanError::kEmptyRemote, plan.error);
  TEST_ASSERT_EQUAL_UINT32(0, plan.entryCount);
  const immichsync::RemoteSnapshot one = remoteSnapshot(1);
  TEST_ASSERT_EQUAL(immichsync::PlanError::kEmptyRemote,
                    immichsync::buildDiffPlan(one, local, true).error);
}

void testCompleteTwoPhotoReplacementIsAllowed() {
  const immichsync::RemoteSnapshot remote = remoteSnapshot(2);
  immichsync::LocalSnapshot local = matchingLocal(remoteSnapshot(78));
  local.lastSuccessfulRemoteCount = 78;
  const immichsync::DiffPlan plan =
      immichsync::buildDiffPlan(remote, local, true);
  TEST_ASSERT_EQUAL(immichsync::PlanError::kNone, plan.error);
  TEST_ASSERT_EQUAL_UINT32(2, plan.unchangedCount);
  TEST_ASSERT_EQUAL_UINT32(76, plan.removeCount);
}

void testAutomatic78To39DropIsAllowed() {
  const immichsync::RemoteSnapshot remote = remoteSnapshot(39);
  immichsync::LocalSnapshot local = matchingLocal(remoteSnapshot(78));
  local.lastSuccessfulRemoteCount = 78;
  const immichsync::DiffPlan plan =
      immichsync::buildDiffPlan(remote, local, true);
  TEST_ASSERT_EQUAL(immichsync::PlanError::kNone, plan.error);
  TEST_ASSERT_EQUAL_UINT32(39, plan.unchangedCount);
  TEST_ASSERT_EQUAL_UINT32(39, plan.removeCount);
}

void testAlbumNotFoundDoesNotMapToEmpty() {
  immichsync::RemoteSnapshot remote;
  remote.status = immichsync::FetchStatus::kAlbumNotFound;
  const immichsync::LocalSnapshot local = matchingLocal(remoteSnapshot(4));
  const immichsync::DiffPlan plan =
      immichsync::buildDiffPlan(remote, local, true);
  TEST_ASSERT_EQUAL(immichsync::PlanError::kAlbumNotFound, plan.error);
  TEST_ASSERT_EQUAL_UINT32(0, plan.entryCount);
}

void testMalformedAndPaginationFailuresAreRejected() {
  immichsync::RemoteSnapshot remote = remoteSnapshot(2);
  remote.paginationComplete = false;
  TEST_ASSERT_EQUAL(immichsync::PlanError::kPaginationIncomplete,
                    immichsync::buildDiffPlan(remote, immichsync::LocalSnapshot(),
                                              true).error);
  remote.paginationComplete = true;
  remote.expectedAssetCount = 3;
  TEST_ASSERT_EQUAL(immichsync::PlanError::kPaginationIncomplete,
                    immichsync::buildDiffPlan(remote, immichsync::LocalSnapshot(),
                                              true).error);
  remote.expectedAssetCount = 2;
  remote.assets[1].complete = false;
  TEST_ASSERT_EQUAL(immichsync::PlanError::kMalformed,
                    immichsync::buildDiffPlan(remote, immichsync::LocalSnapshot(),
                                              true).error);
}

void testRuntimeSafetyRequiresEveryConditionAndSixtyMinuteMargin() {
  immichsync::SafetyConditions conditions;
  conditions.wifiConnected = true;
  conditions.sdMounted = true;
  conditions.otaClear = true;
  conditions.resetClear = true;
  conditions.alarmArmed = true;
  conditions.alarmAudio = false;
  conditions.minutesUntilAlarm = 61;
  TEST_ASSERT_TRUE(immichsync::safeToSync(conditions));
  conditions.minutesUntilAlarm = 60;
  TEST_ASSERT_FALSE(immichsync::safeToSync(conditions));
  conditions.minutesUntilAlarm = 61;
  conditions.otaClear = false;
  TEST_ASSERT_FALSE(immichsync::safeToSync(conditions));
  conditions.otaClear = true;
  conditions.alarmAudio = true;
  TEST_ASSERT_FALSE(immichsync::safeToSync(conditions));
}

void testAutomaticShrinkBoundary() {
  TEST_ASSERT_TRUE(immichsync::automaticShrinkAllowed(2, 78));
  TEST_ASSERT_FALSE(immichsync::automaticShrinkAllowed(1, 78));
}

void testNextPageRequiresExactDecimalSuccessor() {
  std::uint16_t next = 0;
  TEST_ASSERT_TRUE(immichsync::parseNextPage("2", 1, next));
  TEST_ASSERT_EQUAL_UINT16(2, next);
  TEST_ASSERT_TRUE(immichsync::parseNextPage("104", 103, next));
  TEST_ASSERT_EQUAL_UINT16(104, next);
  TEST_ASSERT_FALSE(immichsync::parseNextPage(nullptr, 1, next));
  TEST_ASSERT_FALSE(immichsync::parseNextPage("", 1, next));
  TEST_ASSERT_FALSE(immichsync::parseNextPage("0", 1, next));
  TEST_ASSERT_FALSE(immichsync::parseNextPage("1", 1, next));
  TEST_ASSERT_FALSE(immichsync::parseNextPage("3", 1, next));
  TEST_ASSERT_FALSE(immichsync::parseNextPage("2x", 1, next));
  TEST_ASSERT_FALSE(immichsync::parseNextPage("65536", 65535, next));
}

}  // namespace

int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  UNITY_BEGIN();
  RUN_TEST(testCanonicalAlbumNameIsExact);
  RUN_TEST(testCanonicalEditInputUsesOrderAndCanonicalFieldsButNotIds);
  RUN_TEST(testInitial78ProducesOnlyAdds);
  RUN_TEST(testNoChangeProducesOnlyUnchanged);
  RUN_TEST(testAddEditAndRemoveProduceDeterministicFullPlan);
  RUN_TEST(testZeroAndOneRemoteAreRejectedWithoutRemovals);
  RUN_TEST(testCompleteTwoPhotoReplacementIsAllowed);
  RUN_TEST(testAutomatic78To39DropIsAllowed);
  RUN_TEST(testAlbumNotFoundDoesNotMapToEmpty);
  RUN_TEST(testMalformedAndPaginationFailuresAreRejected);
  RUN_TEST(testRuntimeSafetyRequiresEveryConditionAndSixtyMinuteMargin);
  RUN_TEST(testAutomaticShrinkBoundary);
  RUN_TEST(testNextPageRequiresExactDecimalSuccessor);
  return UNITY_END();
}
