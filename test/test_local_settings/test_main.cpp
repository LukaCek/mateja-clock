#include <unity.h>
#include "LocalSettingsLogic.h"
void setUp(){} void tearDown(){}
void clampsCalendar(){auto d=localsettings::adjust({2026,1,31},1,1);TEST_ASSERT_EQUAL(2,d.month);TEST_ASSERT_EQUAL(28,d.day);d=localsettings::adjust({2024,2,29},2,1);TEST_ASSERT_EQUAL(28,d.day);}
void boundaries(){auto d=localsettings::adjust({2000,1,1},2,-1);TEST_ASSERT_EQUAL(2000,d.year);d=localsettings::adjust({2026,12,31},1,1);TEST_ASSERT_EQUAL(12,d.month);d=localsettings::adjust({2026,12,31},0,1);TEST_ASSERT_EQUAL(31,d.day);}
void refusesFutureAndInvalid(){anniversary::Date now;now.valid=true;now.year=2026;now.month=12;now.day=26;TEST_ASSERT_TRUE(localsettings::canSave({2026,4,11},now));TEST_ASSERT_FALSE(localsettings::canSave({2026,12,27},now));TEST_ASSERT_FALSE(localsettings::canSave({2026,2,30},now));now.valid=false;TEST_ASSERT_FALSE(localsettings::canSave({2026,4,11},now));}
int main(){UNITY_BEGIN();RUN_TEST(clampsCalendar);RUN_TEST(boundaries);RUN_TEST(refusesFutureAndInvalid);return UNITY_END();}
