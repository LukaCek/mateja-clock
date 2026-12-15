#include <unity.h>
#include "AlarmMelodyAssets.h"
void setUp(){}
void tearDown(){}
void test_header(){
 uint8_t h[44]={0};
 memcpy(h,"RIFF",4);memcpy(h+8,"WAVEfmt ",8);memcpy(h+36,"data",4);
 auto put=[&](size_t o,uint32_t v){for(int i=0;i<4;i++)h[o+i]=uint8_t(v>>(8*i));};
 const uint32_t bytes=alarmmelody::minBytes;
 put(4,bytes-8);put(16,16);put(20,0x00010001);put(24,22050);put(28,44100);
 put(32,0x00100002);put(40,bytes-44);
 TEST_ASSERT_TRUE(alarmmelody::headerOk(h,bytes));
 TEST_ASSERT_FALSE(alarmmelody::headerOk(h,bytes-2));
 h[22]=2;TEST_ASSERT_FALSE(alarmmelody::headerOk(h,bytes));
}
void test_bounded_input(){
 uint32_t v;
 TEST_ASSERT_TRUE(alarmmelody::number("4294967295",v,UINT32_MAX));
 TEST_ASSERT_EQUAL_UINT32(UINT32_MAX,v);
 TEST_ASSERT_FALSE(alarmmelody::number("4294967296",v,UINT32_MAX));
 TEST_ASSERT_FALSE(alarmmelody::number("-1",v,8));
 TEST_ASSERT_FALSE(alarmmelody::number("9",v,8));
 uint8_t bytes[2];
 TEST_ASSERT_TRUE(alarmmelody::unhex("ab01",bytes,2));
 TEST_ASSERT_EQUAL_HEX8(0xab,bytes[0]);
 TEST_ASSERT_FALSE(alarmmelody::unhex("abc",bytes,2));
 TEST_ASSERT_FALSE(alarmmelody::unhex("abxx",bytes,2));
 const uint8_t s[]="123456789";
 TEST_ASSERT_EQUAL_HEX32(0xcbf43926,alarmmelody::crc32(0xffffffffu,s,9)^0xffffffffu);
 TEST_ASSERT_EQUAL_STRING("/clock/audio/alarm.wav",alarmmelody::path(255));
}
int main(){UNITY_BEGIN();RUN_TEST(test_header);RUN_TEST(test_bounded_input);return UNITY_END();}
