#include <unity.h>
#include "NtfyOwnerPolicy.h"
void testMailboxBackpressureAndNoOverwrite() {
  ntfyowner::EventSlot slot;
  TEST_ASSERT_FALSE(slot.publish(ntfyowner::Event::None));
  TEST_ASSERT_TRUE(slot.publish(ntfyowner::Event::Record));
  TEST_ASSERT_FALSE(slot.publish(ntfyowner::Event::AckOk));
  TEST_ASSERT_EQUAL_INT(int(ntfyowner::Event::Record),int(slot.peek()));
  slot.consumed(); TEST_ASSERT_TRUE(slot.publish(ntfyowner::Event::AckFailed));
}
void testStockMeasuredBudgetIsNotAnAudioSafeAdmission() {
  const uint32_t audio = ntfyowner::kWavInputBytes + ntfyowner::kAudioAncillaryEstimate;
  TEST_ASSERT_FALSE(ntfyowner::admitHandshake(54832,51188,audio));
  TEST_ASSERT_FALSE(ntfyowner::admitHandshake(ntfyowner::requiredFree(audio),116,audio));
  TEST_ASSERT_TRUE(ntfyowner::admitHandshake(ntfyowner::requiredFree(audio),60000,audio));
  TEST_ASSERT_FALSE(ntfyowner::admitHandshake(ntfyowner::requiredFree(audio)-1,60000,audio));
}
void testAlarmGuardIncludesInvalidTimeAndUnexpectedDue() {
  TEST_ASSERT_TRUE(ntfyowner::alarmGuard(false,false,10080));
  TEST_ASSERT_TRUE(ntfyowner::alarmGuard(true,true,10080));
  TEST_ASSERT_TRUE(ntfyowner::alarmGuard(true,false,5));
  TEST_ASSERT_TRUE(ntfyowner::alarmGuard(true,false,0));
  TEST_ASSERT_FALSE(ntfyowner::alarmGuard(true,false,6));
}
void testWavAdmissionIncludesFirstUseAndContiguousBlock() {
  TEST_ASSERT_FALSE(ntfyowner::admitWavStartup(3756,3188,false));
  TEST_ASSERT_FALSE(ntfyowner::admitWavStartup(50000,15000,false));
  TEST_ASSERT_TRUE(ntfyowner::admitWavStartup(23000,17000,false));
  TEST_ASSERT_TRUE(ntfyowner::admitWavStartup(7000,3000,true));
  TEST_ASSERT_FALSE(ntfyowner::admitWavStartup(7000,3000,false));
}
struct ShortClient {
  unsigned calls = 0; bool zero = false;
  std::size_t write(const uint8_t*,std::size_t n) { ++calls; return zero ? 0 : n>2 ? 2 : n; }
};
void testPartialWritesFinishAndZeroProgressFails() {
  const uint8_t data[7] = {};
  ShortClient client;
  TEST_ASSERT_TRUE(ntfyowner::writeAll(client,data,7,[]{return true;}));
  TEST_ASSERT_EQUAL_UINT32(4,client.calls);
  client.zero = true;
  TEST_ASSERT_FALSE(ntfyowner::writeAll(client,data,7,[]{return true;}));
}
void testCancellationDoesNotSendMoreBytes() {
  const uint8_t data[7] = {}; ShortClient client;
  TEST_ASSERT_FALSE(ntfyowner::writeAll(client,data,7,[&]{return client.calls<1;}));
  TEST_ASSERT_EQUAL_UINT32(1,client.calls);
}
int main() {
  UNITY_BEGIN(); RUN_TEST(testMailboxBackpressureAndNoOverwrite);
  RUN_TEST(testStockMeasuredBudgetIsNotAnAudioSafeAdmission);
  RUN_TEST(testAlarmGuardIncludesInvalidTimeAndUnexpectedDue);
  RUN_TEST(testWavAdmissionIncludesFirstUseAndContiguousBlock);
  RUN_TEST(testPartialWritesFinishAndZeroProgressFails);
  RUN_TEST(testCancellationDoesNotSendMoreBytes); return UNITY_END();
}
