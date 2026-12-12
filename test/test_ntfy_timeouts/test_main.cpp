#include <unity.h>
#include "NtfyTimeouts.h"
struct Fake {
  uint32_t handshake = 0, socket = 0;
  void setHandshakeTimeout(uint32_t v) { handshake = v; }
  void setTimeout(uint32_t v) { socket = v; }
};
void testSecureSettersUseSeconds() {
  Fake f; ntfytimeouts::configureConnect(f);
  TEST_ASSERT_EQUAL_UINT32(3, f.handshake);
  TEST_ASSERT_EQUAL_UINT32(3, f.socket);
  ntfytimeouts::configureConnect(f, ntfytimeouts::kTinyWavHandshakeSeconds);
  TEST_ASSERT_EQUAL_UINT32(10, f.handshake);
  TEST_ASSERT_EQUAL_UINT32(3, f.socket);
}
void testConnectOverloadUsesMilliseconds() {
  TEST_ASSERT_EQUAL_INT32(3000, ntfytimeouts::kTcpConnectMs);
}
void testReadSocketUnitsAndAckDeadline() {
  Fake f; ntfytimeouts::configureRead(f, false);
  TEST_ASSERT_EQUAL_UINT32(2, f.socket);
  ntfytimeouts::configureRead(f, true);
  TEST_ASSERT_EQUAL_UINT32(5, f.socket);
  TEST_ASSERT_EQUAL_UINT32(5000, ntfytimeouts::kAckResponseMs);
}
int main() {
  UNITY_BEGIN(); RUN_TEST(testSecureSettersUseSeconds);
  RUN_TEST(testConnectOverloadUsesMilliseconds);
  RUN_TEST(testReadSocketUnitsAndAckDeadline);
  return UNITY_END();
}
