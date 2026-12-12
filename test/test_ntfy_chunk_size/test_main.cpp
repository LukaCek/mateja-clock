#include <unity.h>
#include <cstring>
#include <initializer_list>
#include "NtfyChunkSize.h"
NtfyChunkSize::Result feed(NtfyChunkSize& decoder,const char* bytes,uint32_t& value) {
  auto result=NtfyChunkSize::Result::More;
  for (const char* p=bytes;*p;++p) {
    result=decoder.feed(uint8_t(*p),value);
    if (result==NtfyChunkSize::Result::Invalid) break;
  }
  return result;
}
void testFragmentedChunkSizeWithExtension() {
  NtfyChunkSize decoder; uint32_t n=0;
  TEST_ASSERT_EQUAL_INT(int(NtfyChunkSize::Result::More),int(feed(decoder,"3",n)));
  feed(decoder,"a;key=val\r",n);
  TEST_ASSERT_EQUAL_INT(int(NtfyChunkSize::Result::Complete),int(feed(decoder,"\n",n)));
  TEST_ASSERT_EQUAL_UINT32(58,n);
}
void testTerminalChunkAndNextHeaderDoNotShareState() {
  NtfyChunkSize decoder; uint32_t n=1;
  TEST_ASSERT_EQUAL_INT(int(NtfyChunkSize::Result::Complete),int(feed(decoder,"0\r\n",n)));
  TEST_ASSERT_EQUAL_UINT32(0,n);
  feed(decoder,"10\r\n",n); TEST_ASSERT_EQUAL_UINT32(16,n);
}
void testInvalidAndOverflowingChunkSizes() {
  for (const char* invalid : {"\r\n","-1\r\n","+1\r\n","1g\r\n","FFFFFFFF\r\n","1\r0\n"}) {
    NtfyChunkSize decoder; uint32_t n=0;
    TEST_ASSERT_EQUAL_INT(int(NtfyChunkSize::Result::Invalid),int(feed(decoder,invalid,n)));
  }
}
void testChunkFramingCannotOverwritePartialJsonRecord() {
  NtfyChunkSize decoder; uint32_t n=0;
  char partial[]="{\"message\":\"hel";
  feed(decoder,"A\r\n",n); feed(decoder,"4\r\n",n);
  TEST_ASSERT_EQUAL_STRING("{\"message\":\"hel",partial);
  TEST_ASSERT_EQUAL_UINT32(4,n);
}
int main() {
  UNITY_BEGIN(); RUN_TEST(testFragmentedChunkSizeWithExtension);
  RUN_TEST(testTerminalChunkAndNextHeaderDoNotShareState);
  RUN_TEST(testInvalidAndOverflowingChunkSizes);
  RUN_TEST(testChunkFramingCannotOverwritePartialJsonRecord); return UNITY_END();
}
