#include <unity.h>

#include "TouchTapLogic.h"

namespace {

bool sample(touchlogic::Debouncer& debounce, bool pressed, std::uint32_t now,
            touchlogic::Event& event) {
  return debounce.sample(pressed, 40, 120, now, event);
}

void testThreePressAndFourReleaseSamplesProduceOneTap() {
  touchlogic::Debouncer debounce;
  touchlogic::Event event;
  TEST_ASSERT_FALSE(sample(debounce, true, 300, event));
  TEST_ASSERT_FALSE(sample(debounce, true, 310, event));
  TEST_ASSERT_FALSE(sample(debounce, true, 320, event));
  TEST_ASSERT_TRUE(debounce.stable());
  TEST_ASSERT_FALSE(sample(debounce, false, 400, event));
  TEST_ASSERT_FALSE(sample(debounce, false, 410, event));
  TEST_ASSERT_FALSE(sample(debounce, false, 420, event));
  TEST_ASSERT_TRUE(sample(debounce, false, 430, event));
  TEST_ASSERT_EQUAL_UINT16(40, event.x);
  TEST_ASSERT_EQUAL_UINT32(110, event.durationMs);
  TEST_ASSERT_FALSE(debounce.stable());
}

void testSinglePhysicalTapCannotDuplicate() {
  touchlogic::Debouncer debounce;
  touchlogic::Event event;
  sample(debounce, true, 300, event);
  sample(debounce, true, 310, event);
  sample(debounce, true, 320, event);
  sample(debounce, false, 400, event);
  sample(debounce, false, 410, event);
  sample(debounce, false, 420, event);
  TEST_ASSERT_TRUE(sample(debounce, false, 430, event));
  TEST_ASSERT_FALSE(sample(debounce, false, 440, event));
}

void testCooldownRejectsSecondTapButNotDelayedMainHandling() {
  touchlogic::Debouncer debounce;
  touchlogic::Event event;
  sample(debounce, true, 300, event); sample(debounce, true, 310, event);
  sample(debounce, true, 320, event); sample(debounce, false, 400, event);
  sample(debounce, false, 410, event); sample(debounce, false, 420, event);
  TEST_ASSERT_TRUE(sample(debounce, false, 430, event));
  // A completed event can sit in a queue while the main loop is delayed.
  TEST_ASSERT_EQUAL_UINT32(110, event.durationMs);
  sample(debounce, true, 500, event); sample(debounce, true, 510, event);
  sample(debounce, true, 520, event); sample(debounce, false, 600, event);
  sample(debounce, false, 610, event); sample(debounce, false, 620, event);
  TEST_ASSERT_FALSE(sample(debounce, false, 630, event));
}

}  // namespace

int main(int argc, char** argv) {
  (void)argc; (void)argv;
  UNITY_BEGIN();
  RUN_TEST(testThreePressAndFourReleaseSamplesProduceOneTap);
  RUN_TEST(testSinglePhysicalTapCannotDuplicate);
  RUN_TEST(testCooldownRejectsSecondTapButNotDelayedMainHandling);
  return UNITY_END();
}
