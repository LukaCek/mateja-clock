#include <unity.h>
#include "TransientAssetIds.h"
void testIdleUsesNoBackingAllocation() {
  TransientAssetIds<128, 40> ids;
  TEST_ASSERT_EQUAL_UINT32(0, ids.bytes()); TEST_ASSERT_NULL(ids.get(0));
}
void testExactCapacityAndCompletionLifetime() {
  TransientAssetIds<128, 40> ids;
  TEST_ASSERT_TRUE(ids.prepare(4)); TEST_ASSERT_EQUAL_UINT32(160, ids.bytes());
  TEST_ASSERT_TRUE(ids.put(0, "old")); TEST_ASSERT_TRUE(ids.put(3, "new"));
  TEST_ASSERT_EQUAL_STRING("new", ids.get(3));
  TEST_ASSERT_FALSE(ids.put(4, "overflow"));
  ids.clear(); TEST_ASSERT_NULL(ids.get(3)); TEST_ASSERT_EQUAL_UINT32(0, ids.bytes());
}
void testBoundsAndFailedPreparePreserveData() {
  TransientAssetIds<128, 40> ids;
  TEST_ASSERT_TRUE(ids.prepare(1)); TEST_ASSERT_TRUE(ids.put(0,"keep"));
  TEST_ASSERT_FALSE(ids.prepare(129)); TEST_ASSERT_EQUAL_STRING("keep",ids.get(0));
  TEST_ASSERT_FALSE(ids.put(0, "1234567890123456789012345678901234567890"));
  TEST_ASSERT_EQUAL_STRING("keep",ids.get(0));
  TEST_ASSERT_TRUE(ids.prepare(0)); TEST_ASSERT_NULL(ids.get(0));
}
int main() {
  UNITY_BEGIN(); RUN_TEST(testIdleUsesNoBackingAllocation);
  RUN_TEST(testExactCapacityAndCompletionLifetime);
  RUN_TEST(testBoundsAndFailedPreparePreserveData); return UNITY_END();
}
