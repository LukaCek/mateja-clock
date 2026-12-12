#include <unity.h>
#include "NetworkLease.h"
#include "SetupPolicy.h"

using namespace setupportal;

void testOnlyLocalRequestCanStartAfterDrain() {
  Session s;
  TEST_ASSERT_TRUE(s.next(1, true, false, false) == Step::Idle);
  TEST_ASSERT_FALSE(s.request(2, true, false));
  TEST_ASSERT_FALSE(s.request(3, false, true));
  TEST_ASSERT_TRUE(s.request(4, false, false));
  TEST_ASSERT_TRUE(s.next(5, false, false, false) == Step::Wait);
  TEST_ASSERT_TRUE(s.next(6, true, false, false) == Step::Start);
}

void testHardDeadlineIncludesWaitAndSurvivesWrap() {
  Session s;
  const uint32_t start = UINT32_MAX - 1000;
  s.request(start, false, false);
  TEST_ASSERT_EQUAL_UINT32(600, s.seconds(start));
  TEST_ASSERT_EQUAL_UINT32(599, s.seconds(start + 1000));
  TEST_ASSERT_TRUE(s.next(start + 10000, true, false, false) == Step::Start);
  s.state = Step::Serve;
  TEST_ASSERT_FALSE(s.request(start + 590000, false, false));
  TEST_ASSERT_EQUAL_UINT32(1, s.seconds(start + 599999));
  TEST_ASSERT_TRUE(s.next(start + 599999, false, false, false) == Step::Serve);
  TEST_ASSERT_TRUE(s.next(start + 600000, false, false, false) == Step::Close);
}

void testCancelAndAlarmWinEvenOnAdmissionTurn() {
  for (int reason = 0; reason < 2; ++reason) {
    for (int serving = 0; serving < 2; ++serving) {
      Session s;
      s.request(42, false, false);
      if (serving) s.state = Step::Serve;
      TEST_ASSERT_TRUE(s.next(43, true, reason == 0, reason == 1) == Step::Close);
      s.finish();
      TEST_ASSERT_EQUAL_UINT32(0, s.started);
      TEST_ASSERT_TRUE(s.next(44, true, false, false) == Step::Idle);
      TEST_ASSERT_TRUE(s.request(45, false, false));
    }
  }
}

void testExclusiveLeaseAndRecovery() {
  NetworkLease lease;
  TEST_ASSERT_TRUE(lease.acquire(NetworkOwner::Ntfy));
  TEST_ASSERT_FALSE(lease.acquire(NetworkOwner::Setup));
  TEST_ASSERT_TRUE(lease.release(NetworkOwner::Ntfy));
  TEST_ASSERT_TRUE(lease.acquire(NetworkOwner::Setup));
  TEST_ASSERT_FALSE(lease.acquire(NetworkOwner::Ota));
  TEST_ASSERT_FALSE(lease.acquire(NetworkOwner::Immich));
  TEST_ASSERT_TRUE(lease.release(NetworkOwner::Setup));
  TEST_ASSERT_TRUE(lease.acquire(NetworkOwner::Immich));
}

Route parse(const char* input) {
  char request[256];
  std::strcpy(request, input);
  return route(request);
}

void testPortalRoutes() {
  TEST_ASSERT_TRUE(parse("GET / HTTP/1.1\r\nHost: 192.168.4.1\r\n\r\n") == Route::Status);
  TEST_ASSERT_TRUE(parse("GET /probe HTTP/1.1\r\nHost: probe.test\r\n\r\n") == Route::Redirect);
  TEST_ASSERT_TRUE(parse("POST /close HTTP/1.1\r\nHost: 192.168.4.1\r\n"
                         "Origin: http://192.168.4.1\r\nContent-Length: 0\r\n\r\n") == Route::Close);
  TEST_ASSERT_TRUE(parse("POST /close HTTP/1.1\r\nHost: 192.168.4.1\r\n\r\n") == Route::Reject);
  TEST_ASSERT_TRUE(parse("POST /close HTTP/1.1\r\nHost: 192.168.4.1\r\n"
                         "Origin: http://other.test\r\n\r\n") == Route::Reject);
  TEST_ASSERT_TRUE(parse("GET / HTTP/1.1\r\nHost: 192.168.4.1\r\nHost: other\r\n\r\n") == Route::Reject);
  TEST_ASSERT_TRUE(parse("GET / HTTP/1.1\r\nHost: 192.168.4.1\r\n\r\nbody") == Route::Reject);
  TEST_ASSERT_TRUE(parse("GET / HTTP/1.1\r\nHost: 192.168.4.1\r\nTransfer-Encoding: chunked\r\n\r\n") == Route::Reject);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(testOnlyLocalRequestCanStartAfterDrain);
  RUN_TEST(testHardDeadlineIncludesWaitAndSurvivesWrap);
  RUN_TEST(testCancelAndAlarmWinEvenOnAdmissionTurn);
  RUN_TEST(testExclusiveLeaseAndRecovery);
  RUN_TEST(testPortalRoutes);
  return UNITY_END();
}
