#include <unity.h>
#include "AudioWifiSleepGuard.h"

struct FakeDriver {
  uint8_t mode = 1;
  bool online = true;
  bool getOk = true;
  bool setOk = true;
  int gets = 0, sets = 0;
  bool connected(){return online;}
  bool get(uint8_t& v){++gets;if(!getOk)return false;v=mode;return true;}
  bool set(uint8_t v){++sets;if(!setOk)return false;mode=v;return true;}
};
void testMinModeAcquiredAndRestored(){FakeDriver d;AudioWifiSleepGuard g;TEST_ASSERT_TRUE(g.acquire(d));TEST_ASSERT_TRUE(g.held());TEST_ASSERT_EQUAL(0,d.mode);TEST_ASSERT_TRUE(g.release(d));TEST_ASSERT_FALSE(g.held());TEST_ASSERT_EQUAL(1,d.mode);}
void testMaxModeAcquiredAndRestored(){FakeDriver d;d.mode=2;AudioWifiSleepGuard g;TEST_ASSERT_TRUE(g.acquire(d));TEST_ASSERT_TRUE(g.release(d));TEST_ASSERT_EQUAL(2,d.mode);}
void testAlreadyNoneNotOwned(){FakeDriver d;d.mode=0;AudioWifiSleepGuard g;TEST_ASSERT_TRUE(g.acquire(d));TEST_ASSERT_FALSE(g.held());TEST_ASSERT_TRUE(g.release(d));TEST_ASSERT_EQUAL(0,d.sets);}
void testOfflineNoChange(){FakeDriver d;d.online=false;AudioWifiSleepGuard g;TEST_ASSERT_FALSE(g.acquire(d));TEST_ASSERT_FALSE(g.held());TEST_ASSERT_EQUAL(0,d.gets);TEST_ASSERT_EQUAL(0,d.sets);}
void testAcquireFailureLeavesAlarmIndependent(){FakeDriver d;AudioWifiSleepGuard g;d.getOk=false;TEST_ASSERT_FALSE(g.acquire(d));TEST_ASSERT_FALSE(g.held());d.getOk=true;d.setOk=false;TEST_ASSERT_FALSE(g.acquire(d));TEST_ASSERT_FALSE(g.held());TEST_ASSERT_EQUAL(1,d.mode);}
void testIdempotentAcquireAndRelease(){FakeDriver d;AudioWifiSleepGuard g;TEST_ASSERT_TRUE(g.acquire(d));TEST_ASSERT_TRUE(g.acquire(d));TEST_ASSERT_EQUAL(1,d.sets);TEST_ASSERT_TRUE(g.release(d));TEST_ASSERT_TRUE(g.release(d));TEST_ASSERT_EQUAL(2,d.sets);}
void testRestoreFailureRetainsPendingUntilRetry(){FakeDriver d;AudioWifiSleepGuard g;TEST_ASSERT_TRUE(g.acquire(d));d.setOk=false;TEST_ASSERT_FALSE(g.release(d));TEST_ASSERT_TRUE(g.held());d.setOk=true;TEST_ASSERT_TRUE(g.release(d));TEST_ASSERT_FALSE(g.held());TEST_ASSERT_EQUAL(1,d.mode);}
void testDriverOffDuringStopRetryAfterReconnect(){FakeDriver d;AudioWifiSleepGuard g;TEST_ASSERT_TRUE(g.acquire(d));d.getOk=false;TEST_ASSERT_FALSE(g.release(d));TEST_ASSERT_TRUE(g.held());d.getOk=true;d.mode=1;TEST_ASSERT_TRUE(g.release(d));TEST_ASSERT_FALSE(g.held());TEST_ASSERT_EQUAL(1,d.sets);}
void testDoNotOverwriteLaterChangedPolicy(){FakeDriver d;AudioWifiSleepGuard g;TEST_ASSERT_TRUE(g.acquire(d));d.mode=2;TEST_ASSERT_TRUE(g.release(d));TEST_ASSERT_FALSE(g.held());TEST_ASSERT_EQUAL(2,d.mode);TEST_ASSERT_EQUAL(1,d.sets);}
void testRetryAcquireCapturesNewPolicy(){FakeDriver d;AudioWifiSleepGuard g;TEST_ASSERT_TRUE(g.acquire(d));d.mode=2;TEST_ASSERT_TRUE(g.acquire(d));TEST_ASSERT_TRUE(g.release(d));TEST_ASSERT_EQUAL(2,d.mode);}
int main(){UNITY_BEGIN();RUN_TEST(testMinModeAcquiredAndRestored);RUN_TEST(testMaxModeAcquiredAndRestored);RUN_TEST(testAlreadyNoneNotOwned);RUN_TEST(testOfflineNoChange);RUN_TEST(testAcquireFailureLeavesAlarmIndependent);RUN_TEST(testIdempotentAcquireAndRelease);RUN_TEST(testRestoreFailureRetainsPendingUntilRetry);RUN_TEST(testDriverOffDuringStopRetryAfterReconnect);RUN_TEST(testDoNotOverwriteLaterChangedPolicy);RUN_TEST(testRetryAcquireCapturesNewPolicy);return UNITY_END();}
