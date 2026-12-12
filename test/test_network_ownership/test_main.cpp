#include <unity.h>
#include "LazyNetworkClient.h"
#include "PinnedTlsCleanup.h"
#include "DetachingHttpClient.h"
namespace {
int constructed = 0, destroyed = 0;
bool destroyedWhileOwned = false;
struct FakeClient {
  FakeClient() { ++constructed; }
  ~FakeClient() {
    ++destroyed;
    destroyedWhileOwned = networkLease().owner() != NetworkOwner::None;
  }
};
}
void testLeaseNeverSharesOwners() {
  NetworkLease lease;
  TEST_ASSERT_FALSE(lease.acquire(NetworkOwner::None));
  TEST_ASSERT_TRUE(lease.acquire(NetworkOwner::Ntfy));
  TEST_ASSERT_FALSE(lease.acquire(NetworkOwner::Ota));
  TEST_ASSERT_FALSE(lease.release(NetworkOwner::Immich));
  TEST_ASSERT_EQUAL_INT(int(NetworkOwner::Ntfy), int(lease.owner()));
  TEST_ASSERT_TRUE(lease.release(NetworkOwner::Ntfy));
  TEST_ASSERT_TRUE(lease.acquire(NetworkOwner::Ota));
}
void testIdleClientAllocatesNothingAndReleasesAfterDestruction() {
  constructed = destroyed = 0; destroyedWhileOwned = false;
  {
    LazyNetworkClient<FakeClient> client(NetworkOwner::Ota);
    TEST_ASSERT_EQUAL_INT(0, constructed);
    TEST_ASSERT_TRUE(client.acquire()); TEST_ASSERT_TRUE(client.acquire());
    TEST_ASSERT_EQUAL_INT(1, constructed);
    TEST_ASSERT_TRUE(bool(client));
  }
  TEST_ASSERT_EQUAL_INT(1, destroyed); TEST_ASSERT_TRUE(destroyedWhileOwned);
  TEST_ASSERT_EQUAL_INT(int(NetworkOwner::None),int(networkLease().owner()));
}
void testContendedLazyClientDoesNotConstructOrTakeAnotherLease() {
  constructed = destroyed = 0;
  LazyNetworkClient<FakeClient> ota(NetworkOwner::Ota), immich(NetworkOwner::Immich);
  TEST_ASSERT_TRUE(ota.acquire()); TEST_ASSERT_FALSE(immich.acquire());
  TEST_ASSERT_EQUAL_INT(1, constructed);
  ota.reset(); TEST_ASSERT_TRUE(immich.acquire()); immich.reset(); immich.reset();
  TEST_ASSERT_EQUAL_INT(2, destroyed);
}
struct PinnedClientModel {
  int value=48, closed=-1, badClose=0;
  int fd() const { return value; }
  int socket() { value=-1; return value; }
  void stop() { if (value>=0) { closed=value; if (!value) ++badClose; } value=0; }
};
void testPinnedCleanupDoesNotHideLiveSocketOrCloseZero() {
  PinnedClientModel client;
  finishPinnedTlsContext(client);
  TEST_ASSERT_EQUAL_INT(48,client.closed);
  TEST_ASSERT_EQUAL_INT(-1,client.value);
  client.stop(); // Model base destructor after adapter.
  TEST_ASSERT_EQUAL_INT(0,client.badClose);
}
void testPinnedCleanupAfterHttpEndDoesNotCloseZero() {
  PinnedClientModel client; client.stop();
  finishPinnedTlsContext(client); client.stop();
  TEST_ASSERT_EQUAL_INT(48,client.closed);
  TEST_ASSERT_EQUAL_INT(0,client.badClose);
}
struct ClosedHttpModel {
  int* _client = nullptr;
  void end() {} // Pinned disconnected branch leaves the borrowed pointer intact.
};
void testHttpDetachBeforeLazyClientDestruction() {
  DetachingHttpClient<ClosedHttpModel> http;
  int object = 0; http._client = &object;
  http.end(); TEST_ASSERT_NULL(http._client);
  http.end(); TEST_ASSERT_NULL(http._client);
}
int main() {
  UNITY_BEGIN(); RUN_TEST(testLeaseNeverSharesOwners);
  RUN_TEST(testIdleClientAllocatesNothingAndReleasesAfterDestruction);
  RUN_TEST(testContendedLazyClientDoesNotConstructOrTakeAnotherLease);
  RUN_TEST(testPinnedCleanupDoesNotHideLiveSocketOrCloseZero);
  RUN_TEST(testPinnedCleanupAfterHttpEndDoesNotCloseZero);
  RUN_TEST(testHttpDetachBeforeLazyClientDestruction);
  return UNITY_END();
}
