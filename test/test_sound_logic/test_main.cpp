#include <unity.h>
#include "SoundLogic.h"
void test_paths() {
  char out[96]; TEST_ASSERT_TRUE(soundlogic::path("morning_dew","1.1.6",out,sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("/clock/audio/morning_dew-1.1.6.wav",out);
  TEST_ASSERT_FALSE(soundlogic::path("../alarm","1.1.6",out,sizeof(out)));
  TEST_ASSERT_FALSE(soundlogic::path("morning_dew","../1",out,sizeof(out)));
  TEST_ASSERT_FALSE(soundlogic::path("morning_dew","1.1.6",out,2));
}
void test_manifest() {
  otalogic::Manifest m;
  strcpy(m.product,"mateja-sound");strcpy(m.version,"1.1.6");strcpy(m.firmware,"sound-morning_dew.wav");m.size=705644;
  memset(m.sha256,'a',64);m.sha256[64]=0;
  TEST_ASSERT_TRUE(soundlogic::manifest(m,"morning_dew"));
  TEST_ASSERT_FALSE(soundlogic::manifest(m,"forest_dawn"));
  m.sha256[3]='Z';TEST_ASSERT_FALSE(soundlogic::manifest(m,"morning_dew"));
  m.sha256[3]='a';m.size=soundlogic::kMaxBytes+1;TEST_ASSERT_FALSE(soundlogic::manifest(m,"morning_dew"));
}
void test_wav() {
  uint8_t h[]={ 'R','I','F','F',38,0,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,1,0,1,0,0x22,0x56,0,0,0x44,0xac,0,0,2,0,16,0,'d','a','t','a',2,0,0,0};
  TEST_ASSERT_TRUE(soundlogic::canonicalWav(h,46));
  TEST_ASSERT_FALSE(soundlogic::canonicalWav(h,48));
  h[22]=2;TEST_ASSERT_FALSE(soundlogic::canonicalWav(h,46));
}
int main(){UNITY_BEGIN();RUN_TEST(test_paths);RUN_TEST(test_manifest);RUN_TEST(test_wav);return UNITY_END();}
