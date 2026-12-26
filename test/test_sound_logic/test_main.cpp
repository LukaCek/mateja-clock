#include <unity.h>
#include "SoundLogic.h"
#include "SoundPreview.h"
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
void test_choice_records() {
  soundlogic::Choice value;
  TEST_ASSERT_TRUE(soundlogic::parseFilename("/clock/audio/gentle_stream-1.1.6.wav",value));
  TEST_ASSERT_EQUAL_STRING("gentle_stream",value.id);
  TEST_ASSERT_EQUAL_STRING("1.1.6",value.version);
  TEST_ASSERT_EQUAL_STRING("Ob potočku",soundlogic::name(value.id));
  char encoded[64];
  TEST_ASSERT_TRUE(soundlogic::encodeSelection(value,encoded,sizeof(encoded)));
  TEST_ASSERT_EQUAL_STRING("gentle_stream 1.1.6\n",encoded);
  soundlogic::Choice roundtrip;
  TEST_ASSERT_TRUE(soundlogic::parseSelection(encoded,roundtrip));
  TEST_ASSERT_EQUAL_STRING(value.id,roundtrip.id);
  TEST_ASSERT_EQUAL_STRING(value.version,roundtrip.version);
  TEST_ASSERT_TRUE(soundlogic::parseSelection("default -\n",roundtrip));
  TEST_ASSERT_EQUAL_STRING("default",roundtrip.id);
  TEST_ASSERT_EQUAL_STRING("",roundtrip.version);
  TEST_ASSERT_FALSE(soundlogic::parseSelection("default 1.1.6\n",roundtrip));
  TEST_ASSERT_FALSE(soundlogic::parseSelection("gentle_stream 1.1.6\nextra",roundtrip));
  TEST_ASSERT_FALSE(soundlogic::parseSelection("gentle_stream 01.1.6\n",roundtrip));
  TEST_ASSERT_FALSE(soundlogic::parseSelection("gentle_stream 1.1.6",roundtrip));
  TEST_ASSERT_FALSE(soundlogic::parseSelection("../alarm 1.1.6\n",roundtrip));
  TEST_ASSERT_FALSE(soundlogic::parseFilename("/clock/audio/.sound.part",roundtrip));
  TEST_ASSERT_FALSE(soundlogic::parseFilename("gentle_stream-1.1.6.wav.tmp",roundtrip));
  TEST_ASSERT_TRUE(soundlogic::parseFilename("future_sound-1.1.6.wav",roundtrip));
  TEST_ASSERT_FALSE(soundlogic::parseFilename("gentle_stream-01.1.6.wav",roundtrip));
}
void test_preview_pending_quiescence_and_cancel() {
  soundpreview::Request r;
  r.queue(100);
  TEST_ASSERT_TRUE(r.pending());
  TEST_ASSERT_EQUAL(soundpreview::PendingAction::Wait,r.poll(101,true,false));
  TEST_ASSERT_EQUAL(soundpreview::PendingAction::Begin,r.poll(102,true,true));
  // Priority changes beat readiness, including a real alarm or lost time.
  TEST_ASSERT_EQUAL(soundpreview::PendingAction::Cancel,r.poll(103,false,true));
  r.cancel();
  TEST_ASSERT_FALSE(r.pending());
  TEST_ASSERT_FALSE(r.failed());
  TEST_ASSERT_EQUAL(soundpreview::PendingAction::Wait,r.poll(104,true,true));
}
void test_preview_queue_timeout_and_retry() {
  soundpreview::Request r;
  const uint32_t t=UINT32_MAX-100;
  r.queue(t);
  TEST_ASSERT_EQUAL(soundpreview::PendingAction::Wait,r.poll(t+soundpreview::kQueueTimeoutMs-1,true,false));
  TEST_ASSERT_EQUAL(soundpreview::PendingAction::Timeout,r.poll(t+soundpreview::kQueueTimeoutMs,true,true));
  r.fail();
  TEST_ASSERT_TRUE(r.failed());
  TEST_ASSERT_FALSE(r.pending());
  r.queue(t+soundpreview::kQueueTimeoutMs+100);
  TEST_ASSERT_FALSE(r.failed());
  r.began();
  TEST_ASSERT_FALSE(r.pending());
  soundpreview::SelectionGrace grace;
  TEST_ASSERT_FALSE(grace.active(t,true));
  grace.note(t);
  TEST_ASSERT_TRUE(grace.active(t+soundpreview::kSelectionGraceMs-1,true));
  TEST_ASSERT_FALSE(grace.active(t+soundpreview::kSelectionGraceMs,true));
  TEST_ASSERT_FALSE(grace.active(t+1,false));
}
void test_preview_window_bound_and_preempt() {
  soundpreview::Window w;
  const uint32_t t=UINT32_MAX-100;
  w.start(t);
  TEST_ASSERT_TRUE(w.active());
  TEST_ASSERT_FALSE(w.expired(t+7999));
  TEST_ASSERT_TRUE(w.expired(t+8000));
  w.stop();
  TEST_ASSERT_FALSE(w.active());
  TEST_ASSERT_FALSE(w.expired(t+8001));
  w.start(t+9000);
  w.stop(); // track change / real alarm preempts, not a second preview
  TEST_ASSERT_FALSE(w.active());
}
int main(){UNITY_BEGIN();RUN_TEST(test_preview_pending_quiescence_and_cancel);RUN_TEST(test_preview_queue_timeout_and_retry);RUN_TEST(test_preview_window_bound_and_preempt);RUN_TEST(test_paths);RUN_TEST(test_manifest);RUN_TEST(test_wav);RUN_TEST(test_choice_records);return UNITY_END();}
